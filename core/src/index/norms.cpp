#include "ir/index/norms.hpp"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

#include "ir/search/weighting.hpp"

namespace ir {
namespace {

constexpr char kMagic[8] = {'M', 'A', 'I', 'I', 'R', 'I', 'D', 'X'};
constexpr std::uint32_t kFlagCompressed = 0x1;

std::string join_path(const std::string& directory, const char* name) {
    std::string path = directory;
    if (!path.empty() && path.back() != '/') {
        path.push_back('/');
    }
    path.append(name);
    return path;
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

bool read_u64(std::FILE* file, std::uint64_t& value) {
    unsigned char bytes[8];
    if (std::fread(bytes, 1, 8, file) != 8) {
        return false;
    }
    value = 0;
    for (int i = 0; i < 8; ++i) {
        value |= static_cast<std::uint64_t>(bytes[i]) << (8 * i);
    }
    return true;
}

void write_u32(std::FILE* file, std::uint32_t value) {
    unsigned char bytes[4] = {
        static_cast<unsigned char>(value & 0xFF),
        static_cast<unsigned char>((value >> 8) & 0xFF),
        static_cast<unsigned char>((value >> 16) & 0xFF),
        static_cast<unsigned char>((value >> 24) & 0xFF),
    };
    std::fwrite(bytes, 1, 4, file);
}

void write_f32(std::FILE* file, float value) {
    std::uint32_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    write_u32(file, bits);
}

}

bool compute_document_norms(const char* directory, NormStats* stats) {
    const auto started = std::chrono::steady_clock::now();
    const std::string base(directory);


    std::FILE* meta = std::fopen(join_path(base, "index.meta").c_str(), "rb");
    if (meta == nullptr) {
        return false;
    }
    char magic[8] = {};
    std::uint32_t version = 0;
    std::uint32_t flags = 0;
    std::uint32_t doc_count = 0;
    std::uint32_t term_count = 0;
    std::uint64_t posting_count = 0;
    std::uint64_t terms_size = 0;
    std::uint64_t postings_size = 0;
    std::uint64_t docs_size = 0;
    std::uint64_t total_tokens = 0;
    const bool header_ok =
        std::fread(magic, 1, sizeof(magic), meta) == sizeof(magic) &&
        std::memcmp(magic, kMagic, sizeof(magic)) == 0 && read_u32(meta, version) &&
        read_u32(meta, flags) && read_u32(meta, doc_count) && read_u32(meta, term_count) &&
        read_u64(meta, posting_count) && read_u64(meta, terms_size) &&
        read_u64(meta, postings_size) && read_u64(meta, docs_size) &&
        read_u64(meta, total_tokens);
    std::fclose(meta);
    if (!header_ok) {
        return false;
    }
    const bool compressed = (flags & kFlagCompressed) != 0;


    std::vector<std::uint32_t> doc_ids;
    doc_ids.reserve(doc_count);
    {
        std::FILE* docs = std::fopen(join_path(base, "docs.bin").c_str(), "rb");
        if (docs == nullptr) {
            return false;
        }
        std::uint32_t stored = 0;
        if (!read_u32(docs, stored)) {
            std::fclose(docs);
            return false;
        }
        std::vector<char> scratch;
        for (std::uint32_t i = 0; i < stored; ++i) {
            std::uint32_t id = 0;
            if (!read_u32(docs, id)) {
                break;
            }
            doc_ids.push_back(id);
            std::uint32_t length = 0;
            bool ok = true;
            for (int field = 0; field < 3 && ok; ++field) {
                if (!read_u32(docs, length)) {
                    ok = false;
                    break;
                }
                scratch.resize(length);
                if (length > 0 && std::fread(scratch.data(), 1, length, docs) != length) {
                    ok = false;
                }
            }
            std::uint32_t ignored = 0;
            ok = ok && read_u32(docs, ignored) && read_u32(docs, ignored);
            if (!ok) {
                break;
            }
        }
        std::fclose(docs);
    }
    if (doc_ids.size() != doc_count) {
        return false;
    }


    std::vector<double> squared(doc_ids.size(), 0.0);


    std::vector<std::pair<std::uint32_t, std::uint32_t>> order;
    order.reserve(doc_ids.size());
    for (std::uint32_t i = 0; i < doc_ids.size(); ++i) {
        order.emplace_back(doc_ids[i], i);
    }
    std::sort(order.begin(), order.end(),
              [](const auto& a, const auto& b) { return a.first < b.first; });

    std::FILE* terms = std::fopen(join_path(base, "terms.bin").c_str(), "rb");
    std::FILE* postings = std::fopen(join_path(base, "postings.bin").c_str(), "rb");
    if (terms == nullptr || postings == nullptr) {
        if (terms != nullptr) std::fclose(terms);
        if (postings != nullptr) std::fclose(postings);
        return false;
    }

    const double document_count_f = static_cast<double>(doc_count > 0 ? doc_count : 1);
    std::vector<unsigned char> buffer;
    for (std::uint32_t term = 0; term < term_count; ++term) {
        std::uint16_t term_length = 0;
        if (!read_u16(terms, term_length)) {
            break;
        }
        std::vector<char> text(term_length);
        if (term_length > 0 && std::fread(text.data(), 1, term_length, terms) != term_length) {
            break;
        }
        std::uint64_t offset = 0;
        std::uint32_t df = 0;
        std::uint32_t cf = 0;
        if (!read_u64(terms, offset) || !read_u32(terms, df) || !read_u32(terms, cf)) {
            break;
        }
        const double idf = idf_weight(static_cast<std::uint32_t>(document_count_f), df);

        if (std::fseek(postings, static_cast<long>(offset), SEEK_SET) != 0) {
            break;
        }
        std::uint32_t stored_df = 0;
        if (!read_u32(postings, stored_df)) {
            break;
        }
        if (!compressed) {
            for (std::uint32_t i = 0; i < stored_df; ++i) {
                std::uint32_t document = 0;
                std::uint32_t frequency = 0;
                if (!read_u32(postings, document) || !read_u32(postings, frequency)) {
                    break;
                }
                const auto found = std::lower_bound(
                    order.begin(), order.end(), document,
                    [](const auto& pair, std::uint32_t value) { return pair.first < value; });
                if (found == order.end() || found->first != document) {
                    continue;
                }
                const double weight = tf_weight(frequency) * idf;
                squared[found->second] += weight * weight;
            }
            continue;
        }

        std::uint32_t gaps_size = 0;
        if (!read_u32(postings, gaps_size)) {
            break;
        }
        buffer.resize(gaps_size);
        if (gaps_size > 0 && std::fread(buffer.data(), 1, gaps_size, postings) != gaps_size) {
            break;
        }
        const std::vector<unsigned char> gaps = buffer;
        std::uint32_t freqs_size = 0;
        if (!read_u32(postings, freqs_size)) {
            break;
        }
        buffer.resize(freqs_size);
        if (freqs_size > 0 && std::fread(buffer.data(), 1, freqs_size, postings) != freqs_size) {
            break;
        }
        std::size_t gap_index = 0;
        std::size_t freq_index = 0;
        std::uint32_t previous = 0;
        for (std::uint32_t i = 0; i < stored_df; ++i) {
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
            while (freq_index < buffer.size()) {
                const unsigned char byte = buffer[freq_index++];
                frequency |= static_cast<std::uint64_t>(byte & 0x7F) << shift;
                shift += 7;
                if ((byte & 0x80) == 0) break;
            }
            const std::uint32_t document = previous + static_cast<std::uint32_t>(gap);
            previous = document;
            const auto found = std::lower_bound(
                order.begin(), order.end(), document,
                [](const auto& pair, std::uint32_t value) { return pair.first < value; });
            if (found == order.end() || found->first != document) {
                continue;
            }
            const double weight = tf_weight(static_cast<std::uint32_t>(frequency)) * idf;
            squared[found->second] += weight * weight;
        }
    }
    std::fclose(terms);
    std::fclose(postings);


    std::FILE* norms = std::fopen(join_path(base, "norms.bin").c_str(), "wb");
    if (norms == nullptr) {
        return false;
    }
    write_u32(norms, static_cast<std::uint32_t>(squared.size()));
    double total = 0.0;
    double maximum = 0.0;
    for (const double value : squared) {
        const auto norm = static_cast<float>(std::sqrt(value));
        write_f32(norms, norm);
        total += norm;
        if (norm > maximum) {
            maximum = norm;
        }
    }
    const std::uint64_t size = static_cast<std::uint64_t>(std::ftell(norms));
    std::fclose(norms);

    if (stats != nullptr) {
        stats->documents = static_cast<std::uint32_t>(squared.size());
        stats->terms = term_count;
        stats->norms_size = size;
        stats->average_norm = squared.empty() ? 0.0 : total / static_cast<double>(squared.size());
        stats->max_norm = maximum;
        stats->seconds =
            std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    }
    return true;
}

}
