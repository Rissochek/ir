#include "ir/index/disk_index.hpp"

#include <sys/stat.h>

#include <algorithm>
#include <cstring>

#include "ir/text/utf8.hpp"
#include "ir/text/tokenizer.hpp"

namespace ir {
namespace {

constexpr char kMagic[8] = {'M', 'A', 'I', 'I', 'R', 'I', 'D', 'X'};
constexpr std::uint32_t kVersion = 1;
constexpr std::uint32_t kFlagCompressed = 0x1;

void write_u32(std::FILE* file, std::uint32_t value) {
    unsigned char bytes[4] = {
        static_cast<unsigned char>(value & 0xFF),
        static_cast<unsigned char>((value >> 8) & 0xFF),
        static_cast<unsigned char>((value >> 16) & 0xFF),
        static_cast<unsigned char>((value >> 24) & 0xFF),
    };
    std::fwrite(bytes, 1, sizeof(bytes), file);
}

void write_u64(std::FILE* file, std::uint64_t value) {
    unsigned char bytes[8];
    for (int i = 0; i < 8; ++i) {
        bytes[i] = static_cast<unsigned char>((value >> (8 * i)) & 0xFF);
    }
    std::fwrite(bytes, 1, sizeof(bytes), file);
}

void write_u16(std::FILE* file, std::uint16_t value) {
    unsigned char bytes[2] = {static_cast<unsigned char>(value & 0xFF),
                              static_cast<unsigned char>((value >> 8) & 0xFF)};
    std::fwrite(bytes, 1, sizeof(bytes), file);
}

bool read_u32(std::FILE* file, std::uint32_t& value) {
    unsigned char bytes[4];
    if (std::fread(bytes, 1, sizeof(bytes), file) != sizeof(bytes)) {
        return false;
    }
    value = static_cast<std::uint32_t>(bytes[0]) | (static_cast<std::uint32_t>(bytes[1]) << 8) |
            (static_cast<std::uint32_t>(bytes[2]) << 16) |
            (static_cast<std::uint32_t>(bytes[3]) << 24);
    return true;
}

bool read_u64(std::FILE* file, std::uint64_t& value) {
    unsigned char bytes[8];
    if (std::fread(bytes, 1, sizeof(bytes), file) != sizeof(bytes)) {
        return false;
    }
    value = 0;
    for (int i = 0; i < 8; ++i) {
        value |= static_cast<std::uint64_t>(bytes[i]) << (8 * i);
    }
    return true;
}

bool read_u16(std::FILE* file, std::uint16_t& value) {
    unsigned char bytes[2];
    if (std::fread(bytes, 1, sizeof(bytes), file) != sizeof(bytes)) {
        return false;
    }
    value = static_cast<std::uint16_t>(static_cast<std::uint16_t>(bytes[0]) |
                                       (static_cast<std::uint16_t>(bytes[1]) << 8));
    return true;
}

std::string join_path(const std::string& directory, const char* name) {
    std::string path = directory;
    if (!path.empty() && path.back() != '/') {
        path.push_back('/');
    }
    path.append(name);
    return path;
}

bool ensure_dir(const std::string& path) {
    struct stat info {};
    if (::stat(path.c_str(), &info) == 0) {
        return (info.st_mode & S_IFDIR) != 0;
    }
    return ::mkdir(path.c_str(), 0755) == 0;
}

std::uint64_t file_size(std::FILE* file) {
    std::fflush(file);
    const long position = std::ftell(file);
    std::fseek(file, 0, SEEK_END);
    const long size = std::ftell(file);
    std::fseek(file, position, SEEK_SET);
    return size < 0 ? 0 : static_cast<std::uint64_t>(size);
}


std::size_t encode_vbyte(std::uint64_t value, unsigned char* out) {
    std::size_t length = 0;
    while (value >= 0x80) {
        out[length++] = static_cast<unsigned char>((value & 0x7F) | 0x80);
        value >>= 7;
    }
    out[length++] = static_cast<unsigned char>(value);
    return length;
}

}

DiskIndexWriter::~DiskIndexWriter() {
    if (file_meta_) std::fclose(file_meta_);
    if (file_terms_) std::fclose(file_terms_);
    if (file_postings_) std::fclose(file_postings_);
    if (file_docs_) std::fclose(file_docs_);
}

bool DiskIndexWriter::open(const char* directory, DiskIndexOptions options) {
    directory_ = directory;
    options_ = options;
    if (!ensure_dir(directory_)) {
        return false;
    }
    file_meta_ = std::fopen(join_path(directory_, "index.meta").c_str(), "wb");
    file_terms_ = std::fopen(join_path(directory_, "terms.bin").c_str(), "wb");
    file_postings_ = std::fopen(join_path(directory_, "postings.bin").c_str(), "wb");
    file_docs_ = std::fopen(join_path(directory_, "docs.bin").c_str(), "wb");
    opened_ = file_meta_ != nullptr && file_terms_ != nullptr && file_postings_ != nullptr &&
              file_docs_ != nullptr;
    if (opened_) {

        write_u32(file_docs_, 0);
    }
    return opened_;
}

bool DiskIndexWriter::add_document(const ForwardRecord& document, const Vector<Token>& tokens) {
    if (!opened_) {
        return false;
    }

    write_u32(file_docs_, document.id);
    write_u32(file_docs_, static_cast<std::uint32_t>(document.title.size()));
    std::fwrite(document.title.data(), 1, document.title.size(), file_docs_);
    write_u32(file_docs_, static_cast<std::uint32_t>(document.url.size()));
    std::fwrite(document.url.data(), 1, document.url.size(), file_docs_);
    write_u32(file_docs_, static_cast<std::uint32_t>(document.source.size()));
    std::fwrite(document.source.data(), 1, document.source.size(), file_docs_);
    write_u32(file_docs_, document.token_count);
    write_u32(file_docs_, document.unique_terms);
    ++doc_count_;

    for (const Token& token : tokens) {
        if (token.text.empty()) {
            continue;
        }
        total_tokens_ += 1;
        PendingTerm* existing = terms_.find(token.text);
        if (existing != nullptr) {
            if (existing->postings.empty() ||
                existing->postings.back().document != document.id) {
                Posting posting;
                posting.document = document.id;
                posting.frequency = 1;
                existing->postings.push_back(posting);
                ++posting_count_;
            } else {
                ++existing->postings.back().frequency;
            }
            continue;
        }
        const StringView stored = arena_.store(token.text);
        PendingTerm term;
        term.text_length = static_cast<std::uint32_t>(stored.size());
        Posting posting;
        posting.document = document.id;
        posting.frequency = 1;
        term.postings.push_back(posting);
        terms_.insert(stored, std::move(term));
        ++posting_count_;
    }
    return true;
}

bool DiskIndexWriter::finish(DiskIndexStats* stats) {
    if (!opened_) {
        return false;
    }


    struct Sortable {
        StringView term;
        PendingTerm* entry;
    };
    Vector<Sortable> ordered;
    ordered.reserve(terms_.size());
    terms_.for_each([&](StringView term, const PendingTerm& entry) {
        ordered.push_back(Sortable{term, const_cast<PendingTerm*>(&entry)});
    });


    Vector<Sortable> scratch;
    scratch.resize(ordered.size());
    const auto merge = [&](auto&& self, std::size_t left, std::size_t right) -> void {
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
            if (ordered[j].term < ordered[i].term) {
                scratch[out++] = ordered[j++];
            } else {
                scratch[out++] = ordered[i++];
            }
        }
        while (i < middle) scratch[out++] = ordered[i++];
        while (j < right) scratch[out++] = ordered[j++];
        for (std::size_t k = left; k < right; ++k) {
            ordered[k] = scratch[k];
        }
    };
    if (ordered.size() > 1) {
        merge(merge, 0, ordered.size());
    }


    std::uint64_t total_term_bytes = 0;
    double total_term_chars = 0.0;
    for (const Sortable& item : ordered) {
        const std::uint64_t posting_offset = file_size(file_postings_);
        PendingTerm& entry = *item.entry;
        const std::uint32_t df = static_cast<std::uint32_t>(entry.postings.size());
        std::uint32_t cf = 0;
        for (const Posting& posting : entry.postings) {
            cf += posting.frequency;
        }

        write_u32(file_postings_, df);
        if (options_.storage == PostingsStorage::Uncompressed) {
            for (const Posting& posting : entry.postings) {
                write_u32(file_postings_, posting.document);
                write_u32(file_postings_, posting.frequency);
            }
        } else {

            Vector<unsigned char> gaps;
            unsigned char buffer[10];
            std::uint32_t previous = 0;
            for (const Posting& posting : entry.postings) {
                const std::uint64_t gap = posting.document - previous;
                previous = posting.document;
                const std::size_t length = encode_vbyte(gap, buffer);
                for (std::size_t k = 0; k < length; ++k) gaps.push_back(buffer[k]);
            }
            Vector<unsigned char> freqs;
            for (const Posting& posting : entry.postings) {
                const std::size_t length = encode_vbyte(posting.frequency, buffer);
                for (std::size_t k = 0; k < length; ++k) freqs.push_back(buffer[k]);
            }
            write_u32(file_postings_, static_cast<std::uint32_t>(gaps.size()));
            std::fwrite(gaps.data(), 1, gaps.size(), file_postings_);
            write_u32(file_postings_, static_cast<std::uint32_t>(freqs.size()));
            std::fwrite(freqs.data(), 1, freqs.size(), file_postings_);
        }

        write_u16(file_terms_, static_cast<std::uint16_t>(item.term.size()));
        std::fwrite(item.term.data(), 1, item.term.size(), file_terms_);
        write_u64(file_terms_, posting_offset);
        write_u32(file_terms_, df);
        write_u32(file_terms_, cf);
        total_term_bytes += item.term.size();

        std::size_t offset = 0;
        while (offset < item.term.size()) {
            const Decoded decoded = utf8_decode(item.term, offset);
            if (decoded.length == 0) break;
            total_term_chars += 1.0;
            offset += decoded.length;
        }
    }


    const std::uint64_t terms_size = file_size(file_terms_);
    const std::uint64_t postings_size = file_size(file_postings_);
    const std::uint64_t docs_size = file_size(file_docs_);


    std::fflush(file_docs_);
    std::fseek(file_docs_, 0, SEEK_SET);
    write_u32(file_docs_, doc_count_);
    std::fflush(file_docs_);
    term_count_for_header_ = static_cast<std::uint32_t>(ordered.size());
    std::fflush(file_meta_);
    std::fseek(file_meta_, 0, SEEK_SET);
    const bool ok = write_header(terms_size, postings_size, docs_size, total_tokens_);

    if (stats != nullptr) {
        stats->terms_size = terms_size;
        stats->postings_size = postings_size;
        stats->docs_size = docs_size;
        stats->total_size = terms_size + postings_size + docs_size + 64;
        stats->term_count = static_cast<std::uint32_t>(ordered.size());
        stats->doc_count = doc_count_;
        stats->posting_count = posting_count_;
        stats->total_tokens = total_tokens_;
        if (!ordered.empty()) {
            stats->average_term_bytes =
                static_cast<double>(total_term_bytes) / static_cast<double>(ordered.size());
            stats->average_term_chars = total_term_chars / static_cast<double>(ordered.size());
        }
    }
    return ok;
}

bool DiskIndexWriter::write_header(std::uint64_t terms_size, std::uint64_t postings_size,
                                   std::uint64_t docs_size, std::uint64_t total_tokens) {
    if (file_meta_ == nullptr) {
        return false;
    }
    std::fwrite(kMagic, 1, sizeof(kMagic), file_meta_);
    write_u32(file_meta_, kVersion);
    const std::uint32_t flags =
        options_.storage == PostingsStorage::VByte ? kFlagCompressed : 0u;
    write_u32(file_meta_, flags);
    write_u32(file_meta_, doc_count_);
    write_u32(file_meta_, term_count_for_header_);
    write_u64(file_meta_, posting_count_);
    write_u64(file_meta_, terms_size);
    write_u64(file_meta_, postings_size);
    write_u64(file_meta_, docs_size);
    write_u64(file_meta_, total_tokens);
    return std::fflush(file_meta_) == 0;
}

DiskIndexReader::~DiskIndexReader() {
    if (postings_) std::fclose(postings_);
}

bool DiskIndexReader::open(const char* directory) {
    const std::string base(directory);
    std::FILE* meta = std::fopen(join_path(base, "index.meta").c_str(), "rb");
    if (meta == nullptr) {
        return false;
    }
    char magic[8] = {};
    if (std::fread(magic, 1, sizeof(magic), meta) != sizeof(magic) ||
        std::memcmp(magic, kMagic, sizeof(magic)) != 0) {
        std::fclose(meta);
        return false;
    }
    std::uint32_t version = 0;
    std::uint32_t flags = 0;
    std::uint32_t doc_count = 0;
    std::uint32_t term_count = 0;
    std::uint64_t posting_count = 0;
    std::uint64_t terms_size = 0;
    std::uint64_t postings_size = 0;
    std::uint64_t docs_size = 0;
    std::uint64_t total_tokens = 0;
    bool ok = read_u32(meta, version) && read_u32(meta, flags) && read_u32(meta, doc_count) &&
              read_u32(meta, term_count) && read_u64(meta, posting_count) &&
              read_u64(meta, terms_size) && read_u64(meta, postings_size) &&
              read_u64(meta, docs_size) && read_u64(meta, total_tokens);
    std::fclose(meta);
    if (!ok || version != kVersion) {
        return false;
    }
    compressed_ = (flags & kFlagCompressed) != 0;


    std::FILE* terms = std::fopen(join_path(base, "terms.bin").c_str(), "rb");
    if (terms == nullptr) {
        return false;
    }
    dictionary_.reserve(static_cast<std::size_t>(term_count) * 2 + 16);
    vocabulary_.reserve(term_count);
    char buffer[1024];
    for (std::uint32_t i = 0; i < term_count; ++i) {
        std::uint16_t length = 0;
        if (!read_u16(terms, length) || length >= sizeof(buffer)) {
            std::fclose(terms);
            return false;
        }
        if (std::fread(buffer, 1, length, terms) != length) {
            std::fclose(terms);
            return false;
        }
        TermRef ref;
        if (!read_u64(terms, ref.posting_offset) || !read_u32(terms, ref.df) ||
            !read_u32(terms, ref.cf)) {
            std::fclose(terms);
            return false;
        }
        const StringView stored = arena_.store(StringView(buffer, length));
        dictionary_.insert(stored, ref);
        vocabulary_.push_back(stored);
    }
    std::fclose(terms);


    std::FILE* docs = std::fopen(join_path(base, "docs.bin").c_str(), "rb");
    if (docs == nullptr) {
        return false;
    }
    std::uint32_t stored_docs = 0;
    read_u32(docs, stored_docs);
    documents_.resize(stored_docs);
    for (std::uint32_t i = 0; i < stored_docs; ++i) {
        ForwardRecord record;
        std::uint32_t length = 0;
        if (!read_u32(docs, record.id)) break;
        if (!read_u32(docs, length)) break;
        record.title.resize(length);
        if (std::fread(record.title.data(), 1, length, docs) != length) break;
        if (!read_u32(docs, length)) break;
        record.url.resize(length);
        if (std::fread(record.url.data(), 1, length, docs) != length) break;
        if (!read_u32(docs, length)) break;
        record.source.resize(length);
        if (std::fread(record.source.data(), 1, length, docs) != length) break;
        read_u32(docs, record.token_count);
        read_u32(docs, record.unique_terms);


        doc_ids_.push_back(record.id);
        documents_[i] = std::move(record);
    }
    std::fclose(docs);
    doc_by_id_.reserve(doc_ids_.size() * 2);
    for (std::size_t i = 0; i < doc_ids_.size(); ++i) {
        doc_by_id_.emplace(doc_ids_[i], i);
    }


    {
        std::FILE* norms = std::fopen(join_path(base, "norms.bin").c_str(), "rb");
        if (norms != nullptr) {
            std::uint32_t count = 0;
            if (read_u32(norms, count) && count == doc_ids_.size()) {
                norms_by_id_.reserve(count * 2);
                for (std::uint32_t i = 0; i < count; ++i) {
                    std::uint32_t bits = 0;
                    if (!read_u32(norms, bits)) {
                        break;
                    }
                    float value = 0.0F;
                    std::memcpy(&value, &bits, sizeof(value));
                    norms_by_id_.emplace(doc_ids_[i], static_cast<double>(value));
                }
                stats_.norms_size =
                    static_cast<std::uint64_t>(count) * sizeof(float) + sizeof(std::uint32_t);
            }
            std::fclose(norms);
        }
    }

    postings_ = std::fopen(join_path(base, "postings.bin").c_str(), "rb");
    if (postings_ == nullptr) {
        return false;
    }

    stats_.terms_size = terms_size;
    stats_.postings_size = postings_size;
    stats_.docs_size = docs_size;
    stats_.total_size = terms_size + postings_size + docs_size + 64;
    stats_.term_count = term_count;
    stats_.doc_count = doc_count;
    stats_.posting_count = posting_count;
    stats_.total_tokens = total_tokens;

    double term_bytes = 0.0;
    double term_chars = 0.0;
    for (const StringView term : vocabulary_) {
        term_bytes += static_cast<double>(term.size());
        std::size_t offset = 0;
        while (offset < term.size()) {
            const Decoded decoded = utf8_decode(term, offset);
            if (decoded.length == 0) break;
            term_chars += 1.0;
            offset += decoded.length;
        }
    }
    if (!vocabulary_.empty()) {
        stats_.average_term_bytes = term_bytes / static_cast<double>(vocabulary_.size());
        stats_.average_term_chars = term_chars / static_cast<double>(vocabulary_.size());
    }
    return true;
}

std::vector<Posting> DiskIndexReader::postings(StringView term) const {
    std::vector<Posting> result;
    const TermRef* ref = dictionary_.find(term);
    if (ref == nullptr || postings_ == nullptr) {
        return result;
    }
    std::FILE* file = postings_;
    std::fseek(file, static_cast<long>(ref->posting_offset), SEEK_SET);
    std::uint32_t df = 0;
    if (!read_u32(file, df)) {
        return result;
    }
    result.reserve(df);
    if (!compressed_) {
        for (std::uint32_t i = 0; i < df; ++i) {
            Posting posting;
            if (!read_u32(file, posting.document) || !read_u32(file, posting.frequency)) {
                break;
            }
            result.push_back(posting);
        }
        return result;
    }

    std::uint32_t gaps_size = 0;
    if (!read_u32(file, gaps_size)) {
        return result;
    }
    std::vector<unsigned char> gaps(gaps_size);
    if (gaps_size > 0 && std::fread(gaps.data(), 1, gaps_size, file) != gaps_size) {
        return result;
    }
    std::uint32_t freqs_size = 0;
    if (!read_u32(file, freqs_size)) {
        return result;
    }
    std::vector<unsigned char> freqs(freqs_size);
    if (freqs_size > 0 && std::fread(freqs.data(), 1, freqs_size, file) != freqs_size) {
        return result;
    }

    std::size_t gap_index = 0;
    std::size_t freq_index = 0;
    std::uint32_t previous = 0;
    for (std::uint32_t i = 0; i < df; ++i) {
        std::uint64_t gap = 0;
        int shift = 0;
        while (gap_index < gaps.size()) {
            const unsigned char byte = gaps[gap_index++];
            gap |= static_cast<std::uint64_t>(byte & 0x7F) << shift;
            shift += 7;
            if ((byte & 0x80) == 0) break;
        }
        std::uint64_t frequency = 0;
        shift = 0;
        while (freq_index < freqs.size()) {
            const unsigned char byte = freqs[freq_index++];
            frequency |= static_cast<std::uint64_t>(byte & 0x7F) << shift;
            shift += 7;
            if ((byte & 0x80) == 0) break;
        }
        Posting posting;
        posting.document = previous + static_cast<std::uint32_t>(gap);
        previous = posting.document;
        posting.frequency = static_cast<std::uint32_t>(frequency);
        result.push_back(posting);
    }
    return result;
}

bool DiskIndexReader::term_stats(StringView term, std::uint32_t* df, std::uint32_t* cf) const {
    const TermRef* reference = dictionary_.find(term);
    if (reference == nullptr) {
        return false;
    }
    if (df != nullptr) {
        *df = reference->df;
    }
    if (cf != nullptr) {
        *cf = reference->cf;
    }
    return true;
}

double DiskIndexReader::document_norm(std::uint32_t id) const {
    const auto found = norms_by_id_.find(id);
    if (found != norms_by_id_.end()) {
        return found->second;
    }


    const ForwardRecord* record = document(id);
    if (record == nullptr || record->token_count == 0) {
        return 1.0;
    }
    return static_cast<double>(record->token_count);
}

const ForwardRecord* DiskIndexReader::document(std::uint32_t id) const {


    if (doc_by_id_.empty()) {
        return nullptr;
    }
    auto it = doc_by_id_.find(id);
    if (it == doc_by_id_.end()) {
        return nullptr;
    }
    return &documents_[it->second];
}

}
