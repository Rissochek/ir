#include <cstdio>
#include <cstdlib>
#include <string>

#include "web_server.hpp"

int main(int argc, char** argv) {
    ir::WebOptions options;
    unsigned short port = 8080;
    for (int i = 1; i < argc; ++i) {
        const std::string argument = argv[i];
        if (argument == "--port" && i + 1 < argc) {
            port = static_cast<unsigned short>(std::stoi(argv[++i]));
        } else if (argument == "--page-size" && i + 1 < argc) {
            options.page_size = static_cast<std::size_t>(std::stoi(argv[++i]));
        } else if (argument == "--stem") {
            options.stem = true;
        } else if (argument == "--no-stem") {
            options.stem = false;
        } else if (!argument.empty() && argument[0] == '-') {
            std::fprintf(stderr, "неизвестный параметр: %s\n", argument.c_str());
            return 1;
        } else {
            options.index_dir = argument;
        }
    }
    if (options.index_dir.empty()) {
        std::fprintf(stderr,
                     "usage: ir_web INDEX_DIR [--port N] [--page-size N] [--stem] [--no-stem]\n");
        return 1;
    }
    return ir::serve_web(options, port);
}
