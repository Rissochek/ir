#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include "commands.hpp"
#include "ir/corpus/corpus_reader.hpp"
#include "ir/stats/zipf.hpp"
#include "ir/stats/zipf_svg.hpp"
#include "ir/text/tokenizer.hpp"
#include "ir/text/utf8.hpp"

namespace {

int usage() {
    std::cout <<
        "ir_cli — лабораторные работы по информационному поиску\n"
        "\n"
        "Usage:\n"
        "  ir_cli tokenize [FILE] [--min N] [--keep-hyphens] [--keep-yo] [--drop-numbers] [--dump]\n"
        "  ir_cli zipf [FILE] [--top N] [--svg PATH] [--rank-from N] [--rank-to N] [--no-fit]\n"
        "  ir_cli stats [FILE]\n"
        "\n"
        "  ir_cli index CORPUS.jsonl OUTPUT_DIR [--work DIR] [--compressed] [--min N]\n"
        "  ir_cli search INDEX_DIR QUERY [--limit N] [--min N] [--stem]\n"
        "  ir_cli search-batch INDEX_DIR QUERIES.txt [--limit N] [--min N]\n"
        "  ir_cli info INDEX_DIR                       (счётчики и размеры индекса)\n"
        "  ir_cli norms INDEX_DIR                      (лаба 13: нормы TF-IDF)\n"
        "  ir_cli rank INDEX_DIR QUERY [--limit N] [--stem]\n"
        "      без операторов — нечёткий TF-IDF; с операторами — булев отбор и TF-IDF\n"
        "\n"
        "FILE по умолчанию — stdin. Пустой аргумент '-' тоже означает stdin.\n";
    return 0;
}

std::string read_all(std::istream& input) {
    std::string content;
    char buffer[1 << 16];
    while (input.good()) {
        input.read(buffer, sizeof(buffer));
        content.append(buffer, static_cast<std::size_t>(input.gcount()));
    }
    return content;
}

std::size_t utf8_length(ir::StringView text) {


    std::size_t count = 0;
    std::size_t offset = 0;
    while (offset < text.size()) {
        const ir::Decoded decoded = ir::utf8_decode(text, offset);
        if (decoded.length == 0) {
            break;
        }
        ++count;
        offset += decoded.length;
    }
    return count;
}

int run_tokenize(const std::string& text, const ir::TokenizerOptions& options, bool dump) {
    ir::Tokenizer tokenizer(options);
    const ir::Vector<ir::Token>& tokens = tokenizer.tokenize(ir::StringView(text.data(), text.size()));

    std::size_t total_length = 0;
    std::size_t total_bytes = 0;
    std::size_t digits = 0;
    for (const ir::Token& token : tokens) {
        const std::size_t length = utf8_length(token.text);
        total_length += length;
        total_bytes += token.text.size();
        if (token.kind == ir::TokenKind::Number) {
            ++digits;
        }
        if (dump) {
            std::cout.write(token.text.data(), static_cast<std::streamsize>(token.text.size()));
            std::cout << '\n';
        }
    }

    const double count = tokens.empty() ? 1.0 : static_cast<double>(tokens.size());
    std::cout << "tokens=" << tokens.size() << '\n'
              << "unique_input_bytes=" << text.size() << '\n'
              << "avg_chars=" << static_cast<double>(total_length) / count << '\n'
              << "avg_bytes=" << static_cast<double>(total_bytes) / count << '\n'
              << "number_tokens=" << digits << '\n';
    return 0;
}


std::vector<std::string> read_document_texts(const std::string& text) {
    std::vector<std::string> documents;
    std::size_t start = 0;
    while (start < text.size()) {
        std::size_t end = text.find('\n', start);
        if (end == std::string::npos) {
            end = text.size();
        }
        std::string_view line(text.data() + start, end - start);
        start = end + 1;
        if (line.empty()) {
            continue;
        }
        if (ir::looks_like_json_object(line)) {
            std::string extracted = ir::json_extract_field(line, "text");
            if (!extracted.empty()) {
                documents.push_back(std::move(extracted));
            }
            continue;
        }
        documents.emplace_back(line);
    }
    return documents;
}

int run_zipf(const std::string& text, const ir::TokenizerOptions& options, std::size_t top,
             const std::string& svg_path, std::size_t rank_from, std::size_t rank_to,
             bool draw_fit) {
    const std::vector<std::string> documents = read_document_texts(text);
    ir::Tokenizer tokenizer(options);
    ir::FrequencyTable table;

    const auto started = std::chrono::steady_clock::now();
    std::size_t bytes = 0;
    for (const std::string& document : documents) {
        bytes += document.size();
        table.add_document(tokenizer.tokenize(ir::StringView(document.data(), document.size())));
    }
    const double elapsed =
        std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();

    const ir::Vector<ir::TermFrequency> ranked = table.ranked();
    const ir::ZipfFit fit = ir::fit_zipf(ranked, rank_from, rank_to);

    std::cout << "documents=" << documents.size() << '\n'
              << "bytes=" << bytes << '\n'
              << "tokens=" << table.total_tokens() << '\n'
              << "distinct_terms=" << table.distinct_terms() << '\n'
              << "seconds=" << elapsed << '\n'
              << "tokens_per_second="
              << (elapsed > 0 ? static_cast<double>(table.total_tokens()) / elapsed : 0.0) << '\n'
              << "zipf_slope=" << fit.slope << '\n'
              << "zipf_intercept_log10=" << fit.intercept / std::log(10.0) << '\n'
              << "zipf_points=" << fit.points << '\n';

    std::cout << "rank\tterm\tfrequency\n";
    const std::size_t limit = top < ranked.size() ? top : ranked.size();
    for (std::size_t i = 0; i < limit; ++i) {
        std::cout << (i + 1) << '\t';
        std::cout.write(ranked[i].term.data(), static_cast<std::streamsize>(ranked[i].term.size()));
        std::cout << '\t' << ranked[i].frequency << '\n';
    }

    if (!svg_path.empty()) {
        ir::ZipfPlotOptions plot;
        plot.rank_from = rank_from;
        plot.rank_to = rank_to;
        plot.draw_fit = draw_fit;
        plot.subtitle = "построено ir_cli по корпусу";
        if (!ir::write_zipf_svg(ranked, fit, plot, svg_path.c_str())) {
            std::cerr << "cannot write svg: " << svg_path << '\n';
            return 1;
        }
        std::cout << "svg=" << svg_path << '\n';
    }
    return 0;
}

}

int main(int argc, char** argv) {
    if (argc < 2) {
        return usage();
    }
    const std::string command = argv[1];
    if (command == "--help" || command == "-h" || command == "help") {
        return usage();
    }

    std::string path;
    ir::TokenizerOptions options;
    bool dump = false;
    std::size_t top = 30;
    std::string svg_path;
    std::size_t rank_from = 1;
    std::size_t rank_to = 0;
    bool draw_fit = true;
    std::string output_dir;
    std::vector<std::string> positional;
    std::string work_dir = "build/work";
    std::string query;
    std::size_t limit = 20;
    bool compressed = false;
    for (int i = 2; i < argc; ++i) {
        const std::string argument = argv[i];
        if (argument == "--min" && i + 1 < argc) {
            options.min_length = static_cast<std::size_t>(std::stoi(argv[++i]));
        } else if (argument == "--keep-hyphens") {
            options.split_hyphenated = false;
        } else if (argument == "--keep-yo") {
            options.fold_yo = false;
        } else if (argument == "--drop-numbers") {
            options.drop_numbers = true;
        } else if (argument == "--dump") {
            dump = true;
        } else if (argument == "--top" && i + 1 < argc) {
            top = static_cast<std::size_t>(std::stoi(argv[++i]));
        } else if (argument == "--svg" && i + 1 < argc) {
            svg_path = argv[++i];
        } else if (argument == "--rank-from" && i + 1 < argc) {
            rank_from = static_cast<std::size_t>(std::stoi(argv[++i]));
        } else if (argument == "--rank-to" && i + 1 < argc) {
            rank_to = static_cast<std::size_t>(std::stoi(argv[++i]));
        } else if (argument == "--no-fit") {
            draw_fit = false;
        } else if (argument == "--stem") {
            options.stem = true;
        } else if (argument == "--compressed") {
            compressed = true;
        } else if (argument == "--work" && i + 1 < argc) {
            work_dir = argv[++i];
        } else if (argument == "--limit" && i + 1 < argc) {
            limit = static_cast<std::size_t>(std::stoi(argv[++i]));
        } else if (argument != "-" && !argument.empty() && argument[0] == '-') {
            std::cerr << "unknown option: " << argument << '\n';
            return 1;
        } else {
            positional.push_back(argument);
        }
    }

    if (positional.size() > 0) {
        path = positional[0];
    }
    if (positional.size() > 1) {
        if (command == "index") {
            output_dir = positional[1];
        } else {
            query = positional[1];
        }
    }


    if (command == "index") {
        if (path.empty()) {
            std::cerr << "usage: ir_cli index CORPUS.jsonl OUTPUT_DIR [--work DIR] [--compressed]\n";
            return 1;
        }
        return ir::run_index(path, output_dir, work_dir, options, compressed);
    }
    if (command == "search") {
        if (path.empty() || query.empty()) {
            std::cerr << "usage: ir_cli search INDEX_DIR QUERY [--limit N]\n";
            return 1;
        }
        return ir::run_search(path, query, limit, options);
    }
    if (command == "rank") {
        if (path.empty() || query.empty()) {
            std::cerr << "usage: ir_cli rank INDEX_DIR QUERY [--limit N]\n";
            return 1;
        }
        return ir::run_rank(path, query, limit, options);
    }
    if (command == "norms") {
        if (path.empty()) {
            std::cerr << "usage: ir_cli norms INDEX_DIR\n";
            return 1;
        }
        return ir::run_norms(path);
    }
    if (command == "info") {
        if (path.empty()) {
            std::cerr << "usage: ir_cli info INDEX_DIR\n";
            return 1;
        }
        return ir::run_info(path);
    }
    if (command == "search-batch") {
        if (path.empty() || query.empty()) {
            std::cerr << "usage: ir_cli search-batch INDEX_DIR QUERIES.txt [--limit N]\n";
            return 1;
        }
        return ir::run_search_batch(path, query, limit, options);
    }

    std::ifstream file;
    std::string text;
    if (path.empty() || path == "-") {
        text = read_all(std::cin);
    } else {
        file.open(path, std::ios::binary);
        if (!file) {
            std::cerr << "cannot open file: " << path << '\n';
            return 1;
        }
        text = read_all(file);
    }

    if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xEF &&
        static_cast<unsigned char>(text[1]) == 0xBB &&
        static_cast<unsigned char>(text[2]) == 0xBF) {
        text.erase(0, 3);
    }

    if (command == "tokenize") {
        return run_tokenize(text, options, dump);
    }
    if (command == "zipf") {
        return run_zipf(text, options, top, svg_path, rank_from, rank_to, draw_fit);
    }
    if (command == "stats") {
        ir::Tokenizer tokenizer(options);
        const ir::Vector<ir::Token>& tokens = tokenizer.tokenize(ir::StringView(text.data(), text.size()));
        std::cout << "bytes=" << text.size() << '\n' << "tokens=" << tokens.size() << '\n';
        return 0;
    }

    std::cerr << "unknown command: " << command << '\n';
    return 1;
}
