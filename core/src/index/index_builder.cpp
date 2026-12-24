#include "ir/index/index_builder.hpp"

#include <sys/stat.h>

#include <algorithm>
#include <cstring>
#include <memory>

namespace ir {
namespace {


constexpr std::uint16_t kSegmentEnd = 0xFFFF;

void write_u16(std::FILE* file, std::uint16_t value) {
    const unsigned char bytes[2] = {static_cast<unsigned char>(value & 0xFF),
                                    static_cast<unsigned char>(value >> 8)};
    std::fwrite(bytes, 1, 2, file);
}

void write_u32(std::FILE* file, std::uint32_t value) {
    const unsigned char bytes[4] = {static_cast<unsigned char>(value & 0xFF),
                                    static_cast<unsigned char>((value >> 8) & 0xFF),
                                    static_cast<unsigned char>((value >> 16) & 0xFF),
                                    static_cast<unsigned char>((value >> 24) & 0xFF)};
    std::fwrite(bytes, 1, 4, file);
}

void write_u64(std::FILE* file, std::uint64_t value) {
    unsigned char bytes[8];
    for (int i = 0; i < 8; ++i) {
        bytes[i] = static_cast<unsigned char>((value >> (8 * i)) & 0xFF);
    }
    std::fwrite(bytes, 1, 8, file);
}

bool read_u16(std::FILE* file, std::uint16_t& value) {
    unsigned char bytes[2];
    if (std::fread(bytes, 1, 2, file) != 2) {
        return false;
    }
    value = static_cast<std::uint16_t>(bytes[0] | (bytes[1] << 8));
    return true;
}

bool read_u32(std::FILE* file, std::uint32_t& value) {
    unsigned char bytes[4];
    if (std::fread(bytes, 1, 4, file) != 4) {
        return false;
    }
    value = static_cast<std::uint32_t>(bytes[0]) | (static_cast<std::uint32_t>(bytes[1]) << 8) |
            (static_cast<std::uint32_t>(bytes[2]) << 16) |
            (static_cast<std::uint32_t>(bytes[3]) << 24);
    return true;
}

std::string join(const std::string& base, const std::string& name) {
    std::string path = base;
    if (!path.empty() && path.back() != '/') {
        path.push_back('/');
    }
    path.append(name);
    return path;
}

std::uint64_t tell(std::FILE* file) {
    std::fflush(file);
    const long position = std::ftell(file);
    return position < 0 ? 0 : static_cast<std::uint64_t>(position);
}

void encode_vbyte(std::uint64_t value, std::vector<unsigned char>& out) {
    while (value >= 0x80) {
        out.push_back(static_cast<unsigned char>((value & 0x7F) | 0x80));
        value >>= 7;
    }
    out.push_back(static_cast<unsigned char>(value));
}

}

IndexBuilder::~IndexBuilder() {
    if (forward_ != nullptr) {
        std::fclose(forward_);
    }
}

bool IndexBuilder::open(const char* work_directory, BuildOptions options) {
    work_directory_ = work_directory;
    options_ = options;
    if (!ensure_directory(work_directory_.c_str())) {
        return false;
    }
    forward_path_ = join(work_directory_, "forward.bin");
    forward_ = std::fopen(forward_path_.c_str(), "wb");
    opened_ = forward_ != nullptr;
    return opened_;
}

bool IndexBuilder::add_document(std::uint32_t document_id, StringView title, StringView url,
                                StringView source, const Vector<Token>& tokens) {
    if (!opened_) {
        return false;
    }


    write_u32(forward_, document_id);
    write_u32(forward_, static_cast<std::uint32_t>(title.size()));
    std::fwrite(title.data(), 1, title.size(), forward_);
    write_u32(forward_, static_cast<std::uint32_t>(url.size()));
    std::fwrite(url.data(), 1, url.size(), forward_);
    write_u32(forward_, static_cast<std::uint32_t>(source.size()));
    std::fwrite(source.data(), 1, source.size(), forward_);
    write_u32(forward_, static_cast<std::uint32_t>(tokens.size()));

    std::uint32_t unique_terms = 0;
    {
        StringMap<char> seen;
        for (const Token& token : tokens) {
            if (token.text.empty()) {
                continue;
            }
            if (!seen.contains(token.text)) {
                seen.insert(token.text, 1);
                ++unique_terms;
            }
        }
    }
    write_u32(forward_, unique_terms);

    for (const Token& token : tokens) {
        if (token.text.empty()) {
            continue;
        }
        ++total_tokens_;
        PendingTerm* existing = terms_.find(token.text);
        if (existing != nullptr) {
            if (existing->postings.empty() || existing->postings.back().document != document_id) {
                Posting posting;
                posting.document = document_id;
                posting.frequency = 1;
                existing->postings.push_back(posting);
                pending_bytes_ += sizeof(Posting);
                ++posting_pairs_;
            } else {
                ++existing->postings.back().frequency;
            }
            continue;
        }
        const StringView stored = arena_.store(token.text);
        PendingTerm term;
        Posting posting;
        posting.document = document_id;
        posting.frequency = 1;
        term.postings.push_back(posting);


        terms_.insert(stored, std::move(term));
        pending_bytes_ += sizeof(Posting) + stored.size() + 48;
        ++posting_pairs_;
    }

    ++document_count_;
    if (pending_bytes_ >= options_.segment_bytes ||
        terms_.size() >= options_.max_terms_in_memory) {
        if (!flush_segment()) {
            return false;
        }
    }
    return true;
}

bool IndexBuilder::flush_segment() {
    if (terms_.size() == 0) {
        return true;
    }
    struct Item {
        StringView term;
        PendingTerm* entry;
    };
    Vector<Item> items;
    items.reserve(terms_.size());
    terms_.for_each([&](StringView term, const PendingTerm& entry) {
        items.push_back(Item{term, const_cast<PendingTerm*>(&entry)});
    });

    Vector<Item> scratch;
    scratch.resize(items.size());
    auto merge = [&](auto&& self, std::size_t left, std::size_t right) -> void {
        if (right - left < 2) {
            return;
        }
        const std::size_t middle = left + (right - left) / 2;
        self(self, left, middle);
        self(self, middle, right);
        std::size_t i = left;
        std::size_t j = middle;
        std::size_t out = left;
        while (i < middle && j < right) {
            if (items[j].term < items[i].term) {
                scratch[out++] = items[j++];
            } else {
                scratch[out++] = items[i++];
            }
        }
        while (i < middle) scratch[out++] = items[i++];
        while (j < right) scratch[out++] = items[j++];
        for (std::size_t k = left; k < right; ++k) {
            items[k] = scratch[k];
        }
    };
    if (items.size() > 1) {
        merge(merge, 0, items.size());
    }

    const std::string path =
        join(work_directory_, "seg-" + std::to_string(segment_paths_.size()) + ".bin");
    std::FILE* file = std::fopen(path.c_str(), "wb");
    if (file == nullptr) {
        return false;
    }
    for (const Item& item : items) {
        for (const Posting& posting : item.entry->postings) {
            write_u16(file, static_cast<std::uint16_t>(item.term.size()));
            std::fwrite(item.term.data(), 1, item.term.size(), file);
            write_u32(file, posting.document);
            write_u32(file, posting.frequency);
        }
    }
    write_u16(file, kSegmentEnd);
    std::fclose(file);
    segment_paths_.push_back(path);


    terms_ = StringMap<PendingTerm>();
    arena_ = TermArena();
    pending_bytes_ = 0;
    return true;
}

namespace {

class SegmentCursor {
public:
    explicit SegmentCursor(const std::string& path) { file_ = std::fopen(path.c_str(), "rb"); }
    ~SegmentCursor() {
        if (file_ != nullptr) {
            std::fclose(file_);
        }
    }
    SegmentCursor(const SegmentCursor&) = delete;
    SegmentCursor& operator=(const SegmentCursor&) = delete;

    [[nodiscard]] bool valid() const { return file_ != nullptr && !ended_; }

    bool advance() {
        if (file_ == nullptr || ended_) {
            return false;
        }
        std::uint16_t length = 0;
        if (!read_u16(file_, length) || length == kSegmentEnd) {
            ended_ = true;
            return false;
        }
        term_.resize(length);
        if (length > 0 && std::fread(term_.data(), 1, length, file_) != length) {
            ended_ = true;
            return false;
        }
        if (!read_u32(file_, document_) || !read_u32(file_, frequency_)) {
            ended_ = true;
            return false;
        }
        return true;
    }

    [[nodiscard]] const std::string& term() const { return term_; }
    [[nodiscard]] std::uint32_t document() const { return document_; }
    [[nodiscard]] std::uint32_t frequency() const { return frequency_; }

private:
    std::FILE* file_ = nullptr;
    std::string term_;
    std::uint32_t document_ = 0;
    std::uint32_t frequency_ = 0;
    bool ended_ = false;
};

}

bool IndexBuilder::merge_segments(const char* output_directory) {
    const std::string out(output_directory);

    std::vector<std::unique_ptr<SegmentCursor>> cursors;
    cursors.reserve(segment_paths_.size());
    for (const std::string& path : segment_paths_) {
        cursors.push_back(std::make_unique<SegmentCursor>(path));
        cursors.back()->advance();
    }

    std::FILE* terms = std::fopen(join(out, "terms.bin").c_str(), "wb");
    std::FILE* postings = std::fopen(join(out, "postings.bin").c_str(), "wb");
    if (terms == nullptr || postings == nullptr) {
        if (terms != nullptr) std::fclose(terms);
        if (postings != nullptr) std::fclose(postings);
        return false;
    }

    std::uint64_t posting_pairs = 0;
    std::uint32_t distinct_terms = 0;

    while (true) {


        std::string current;
        bool found = false;
        for (const auto& cursor : cursors) {
            if (!cursor->valid()) {
                continue;
            }
            if (!found || cursor->term() < current) {
                current = cursor->term();
                found = true;
            }
        }
        if (!found) {
            break;
        }

        struct Entry {
            std::uint32_t document;
            std::uint32_t frequency;
        };
        std::vector<Entry> entries;
        for (auto& cursor : cursors) {
            while (cursor->valid() && cursor->term() == current) {
                entries.push_back(Entry{cursor->document(), cursor->frequency()});
                cursor->advance();
            }
        }
        std::sort(entries.begin(), entries.end(),
                  [](const Entry& a, const Entry& b) { return a.document < b.document; });
        std::vector<Entry> merged;
        merged.reserve(entries.size());
        for (const Entry& entry : entries) {
            if (!merged.empty() && merged.back().document == entry.document) {
                merged.back().frequency += entry.frequency;
            } else {
                merged.push_back(entry);
            }
        }

        const std::uint32_t df = static_cast<std::uint32_t>(merged.size());
        std::uint32_t collection_frequency = 0;
        for (const Entry& entry : merged) {
            collection_frequency += entry.frequency;
        }


        const std::uint64_t posting_offset = tell(postings);
        write_u32(postings, df);
        if (options_.storage == PostingsStorage::Uncompressed) {
            for (const Entry& entry : merged) {
                write_u32(postings, entry.document);
                write_u32(postings, entry.frequency);
            }
        } else {
            std::vector<unsigned char> gaps;
            std::vector<unsigned char> frequencies;
            gaps.reserve(merged.size() * 2);
            frequencies.reserve(merged.size());
            std::uint32_t previous = 0;
            for (const Entry& entry : merged) {
                encode_vbyte(entry.document - previous, gaps);
                previous = entry.document;
                encode_vbyte(entry.frequency, frequencies);
            }
            write_u32(postings, static_cast<std::uint32_t>(gaps.size()));
            std::fwrite(gaps.data(), 1, gaps.size(), postings);
            write_u32(postings, static_cast<std::uint32_t>(frequencies.size()));
            std::fwrite(frequencies.data(), 1, frequencies.size(), postings);
        }

        write_u16(terms, static_cast<std::uint16_t>(current.size()));
        std::fwrite(current.data(), 1, current.size(), terms);
        write_u64(terms, posting_offset);
        write_u32(terms, df);
        write_u32(terms, collection_frequency);

        posting_pairs += df;
        ++distinct_terms;
    }

    const std::uint64_t terms_size = tell(terms);
    const std::uint64_t postings_size = tell(postings);
    std::fclose(terms);
    std::fclose(postings);


    std::FILE* forward_in = std::fopen(forward_path_.c_str(), "rb");
    std::FILE* docs = std::fopen(join(out, "docs.bin").c_str(), "wb");
    if (forward_in == nullptr || docs == nullptr) {
        if (forward_in != nullptr) std::fclose(forward_in);
        if (docs != nullptr) std::fclose(docs);
        return false;
    }
    write_u32(docs, document_count_);
    char buffer[1 << 16];
    while (true) {
        const std::size_t read = std::fread(buffer, 1, sizeof(buffer), forward_in);
        if (read == 0) {
            break;
        }
        std::fwrite(buffer, 1, read, docs);
    }
    std::fclose(forward_in);
    const std::uint64_t docs_size = tell(docs);
    std::fclose(docs);


    std::FILE* meta = std::fopen(join(out, "index.meta").c_str(), "wb");
    if (meta == nullptr) {
        return false;
    }
    const char magic[8] = {'M', 'A', 'I', 'I', 'R', 'I', 'D', 'X'};
    std::fwrite(magic, 1, 8, meta);
    write_u32(meta, 1);
    write_u32(meta, options_.storage == PostingsStorage::VByte ? 1u : 0u);
    write_u32(meta, document_count_);
    write_u32(meta, distinct_terms);
    write_u64(meta, posting_pairs);
    write_u64(meta, terms_size);
    write_u64(meta, postings_size);
    write_u64(meta, docs_size);
    write_u64(meta, total_tokens_);
    std::fclose(meta);
    return true;
}

bool IndexBuilder::finish(const char* output_directory, BuildStats* stats) {
    if (!opened_) {
        return false;
    }
    if (!flush_segment()) {
        return false;
    }
    std::fflush(forward_);
    std::fclose(forward_);
    forward_ = nullptr;

    if (!ensure_directory(output_directory)) {
        return false;
    }
    if (!merge_segments(output_directory)) {
        return false;
    }
    if (stats != nullptr) {
        stats->documents = document_count_;
        stats->total_tokens = total_tokens_;
        stats->segments_flushed = segment_paths_.size();
        stats->posting_pairs = posting_pairs_;
    }
    return true;
}

}
