#include "commands.hpp"

#include "ir/index/norms.hpp"
#include "ir/search/tfidf.hpp"

#include <chrono>
#include <functional>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include "ir/corpus/corpus_reader.hpp"
#include "ir/index/disk_index.hpp"
#include "ir/index/index_builder.hpp"
#include "ir/search/boolean_search.hpp"
#include "ir/text/tokenizer.hpp"
#include "ir/text/utf8.hpp"

namespace ir {
namespace {


bool stream_corpus(const std::string& path,
                   const std::function<bool(const std::string&, const std::string&,
                                            const std::string&, const std::string&,
                                            const std::string&)>& on_document) {
    std::ifstream input(path);
    if (!input) {
        std::cerr << "не удалось открыть корпус: " << path << '\n';
        return false;
    }
    std::string line;
    while (std::getline(input, line)) {
        if (line.empty()) {
            continue;
        }
        const std::string id = json_extract_field(line, "id");
        const std::string title = json_extract_field(line, "title");
        const std::string url = json_extract_field(line, "url");
        const std::string text = json_extract_field(line, "text");
        const std::string source = json_extract_field(line, "source");
        if (!on_document(id, title, url, text, source)) {
            return false;
        }
    }
    return true;
}

}

int run_index(const std::string& corpus_path, const std::string& output_dir,
              const std::string& work_dir, const TokenizerOptions& tokenizer_options,
              bool compressed) {
    BuildOptions options;
    options.storage = compressed ? PostingsStorage::VByte : PostingsStorage::Uncompressed;

    IndexBuilder builder;
    if (!builder.open(work_dir.c_str(), options)) {
        std::cerr << "не удалось создать рабочий каталог: " << work_dir << '\n';
        return 1;
    }

    Tokenizer tokenizer(tokenizer_options);
    std::uint64_t documents = 0;
    std::uint64_t bytes = 0;
    std::uint64_t tokens_total = 0;
    const auto started = std::chrono::steady_clock::now();

    const bool ok = stream_corpus(
        corpus_path,
        [&](const std::string& id, const std::string& title, const std::string& url,
            const std::string& text, const std::string& source) {
            if (id.empty()) {
                return true;
            }
            const Vector<Token>& tokens =
                tokenizer.tokenize(StringView(text.data(), text.size()));

            const StringView source_view =
                source.empty() ? StringView("unknown") : StringView(source.data(), source.size());
            const bool added = builder.add_document(
                static_cast<std::uint32_t>(std::stoul(id)), StringView(title.data(), title.size()),
                StringView(url.data(), url.size()), source_view, tokens);
            ++documents;
            bytes += text.size();
            tokens_total += tokens.size();
            if (documents % 10000 == 0) {
                const double elapsed = std::chrono::duration<double>(
                                           std::chrono::steady_clock::now() - started)
                                           .count();
                std::cout << "документов " << documents << ", " << bytes / 1000000 << " МБ, "
                          << static_cast<double>(documents) / elapsed << " док/с\n"
                          << std::flush;
            }
            return added;
        });

    if (!ok) {
        std::cerr << "ошибка чтения корпуса\n";
        return 1;
    }

    BuildStats stats;
    if (!builder.finish(output_dir.c_str(), &stats)) {
        std::cerr << "ошибка записи индекса\n";
        return 1;
    }
    const double elapsed =
        std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();


    DiskIndexReader reader;
    if (!reader.open(output_dir.c_str())) {
        std::cerr << "индекс записан, но не читается\n";
        return 1;
    }
    const DiskIndexStats& disk = reader.stats();
    std::cout << "документов=" << disk.doc_count << '\n'
              << "термов=" << disk.term_count << '\n'
              << "постингов=" << disk.posting_count << '\n'
              << "токенов=" << disk.total_tokens << '\n'
              << "сегментов=" << stats.segments_flushed << '\n'
              << "terms_bytes=" << disk.terms_size << '\n'
              << "postings_bytes=" << disk.postings_size << '\n'
              << "docs_bytes=" << disk.docs_size << '\n'
              << "total_bytes=" << disk.total_size << '\n'
              << "сжатие=" << (compressed ? "vbyte" : "none") << '\n'
              << "секунд=" << elapsed << '\n'
              << "документов_в_секунду=" << (elapsed > 0 ? disk.doc_count / elapsed : 0.0) << '\n'
              << "средний_терм_байт=" << disk.average_term_bytes << '\n'
              << "средний_терм_символов=" << disk.average_term_chars << '\n';
    return 0;
}

int run_search(const std::string& index_dir, const std::string& query, std::size_t limit,
               const TokenizerOptions& tokenizer_options) {
    DiskIndexReader reader;
    if (!reader.open(index_dir.c_str())) {
        std::cerr << "не удалось открыть индекс: " << index_dir << '\n';
        return 1;
    }
    const BooleanSearcher searcher(reader, tokenizer_options);
    const SearchResult result = searcher.search(StringView(query.data(), query.size()), limit);
    if (!result.ok) {
        std::cerr << "ошибка запроса: " << result.error << '\n';
        return 1;
    }
    std::cout << "query=" << query << '\n'
              << "candidates=" << result.candidates << '\n'
              << "seconds=" << result.seconds << '\n'
              << "postings_read=" << result.postings_read << '\n';
    std::size_t rank = 1;
    for (const SearchHit& hit : result.hits) {
        std::cout << rank++ << '\t' << hit.document << '\t' << hit.title << '\t' << hit.url << '\n';
    }
    return 0;
}

int run_info(const std::string& index_dir) {
    DiskIndexReader reader;
    if (!reader.open(index_dir.c_str())) {
        std::cerr << "не удалось открыть индекс: " << index_dir << '\n';
        return 1;
    }
    const DiskIndexStats& disk = reader.stats();
    std::cout << "документов=" << disk.doc_count << '\n'
              << "термов=" << disk.term_count << '\n'
              << "постингов=" << disk.posting_count << '\n'
              << "токенов=" << disk.total_tokens << '\n'
              << "terms_bytes=" << disk.terms_size << '\n'
              << "postings_bytes=" << disk.postings_size << '\n'
              << "docs_bytes=" << disk.docs_size << '\n'
              << "norms_bytes=" << disk.norms_size << '\n'
              << "total_bytes=" << disk.total_size << '\n'
              << "нормы=" << (reader.has_norms() ? "tfidf" : "нет") << '\n'
              << "средний_терм_байт=" << disk.average_term_bytes << '\n'
              << "средний_терм_символов=" << disk.average_term_chars << '\n';
    return 0;
}

int run_search_batch(const std::string& index_dir, const std::string& queries_path,
                     std::size_t limit, const TokenizerOptions& tokenizer_options) {
    DiskIndexReader reader;
    if (!reader.open(index_dir.c_str())) {
        std::cerr << "не удалось открыть индекс: " << index_dir << '\n';
        return 1;
    }
    std::ifstream queries_file;
    std::istream* queries = &std::cin;
    if (queries_path != "-") {
        queries_file.open(queries_path);
        if (!queries_file) {
            std::cerr << "не удалось открыть файл запросов: " << queries_path << '\n';
            return 1;
        }
        queries = &queries_file;
    }
    const BooleanSearcher searcher(reader, tokenizer_options);
    std::string line;
    std::uint64_t total_seconds_micro = 0;
    std::size_t count = 0;
    while (std::getline(*queries, line)) {
        if (line.empty() || line[0] == '#') {
            continue;
        }
        const SearchResult result = searcher.search(StringView(line.data(), line.size()), limit);
        ++count;
        total_seconds_micro += static_cast<std::uint64_t>(result.seconds * 1e6);
        std::cout << "Q: " << line << '\n';
        if (!result.ok) {
            std::cout << "  ошибка: " << result.error << '\n';
            continue;
        }
        std::cout << "  найдено=" << result.candidates << " время=" << result.seconds << "с\n";
        std::size_t rank = 1;
        for (const SearchHit& hit : result.hits) {
            std::cout << "  " << rank++ << ". " << hit.title << '\n';
        }
    }
    if (count > 0) {
        std::cout << "запросов=" << count
                  << " среднее_время_мс=" << (total_seconds_micro / count) / 1000.0 << '\n';
    }
    return 0;
}

int run_norms(const std::string& index_dir) {
    NormStats stats;
    if (!compute_document_norms(index_dir.c_str(), &stats)) {
        std::cerr << "не удалось посчитать нормы: " << index_dir << '\n';
        return 1;
    }
    std::cout << "документов=" << stats.documents << '\n'
              << "термов=" << stats.terms << '\n'
              << "norms_bytes=" << stats.norms_size << '\n'
              << "средняя_норма=" << stats.average_norm << '\n'
              << "максимальная_норма=" << stats.max_norm << '\n'
              << "секунд=" << stats.seconds << '\n';
    return 0;
}

int run_rank(const std::string& index_dir, const std::string& query, std::size_t limit,
             const TokenizerOptions& tokenizer_options) {
    DiskIndexReader reader;
    if (!reader.open(index_dir.c_str())) {
        std::cerr << "не удалось открыть индекс: " << index_dir << '\n';
        return 1;
    }
    const TfIdfRanker ranker(reader, tokenizer_options);
    const RankedResult result = ranker.search(StringView(query.data(), query.size()), limit);
    if (!result.ok) {
        std::cerr << "ошибка запроса: " << result.error << '\n';
        return 1;
    }
    std::cout << "query=" << query << '\n'
              << "candidates=" << result.candidates << '\n'
              << "seconds=" << result.seconds << '\n'
              << "postings_read=" << result.postings_read << '\n'
              << "norms=" << (reader.has_norms() ? "tfidf" : "длина") << '\n';
    std::size_t rank = 1;
    for (const RankedHit& hit : result.hits) {
        std::cout << rank++ << '\t' << hit.document << '\t' << hit.score << '\t' << hit.title
                  << '\t' << hit.url << '\n';
    }
    return 0;
}

}
