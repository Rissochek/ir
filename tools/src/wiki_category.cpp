#include <cstdio>
#include <fstream>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "ir/corpus/wiki_dump.hpp"

namespace {

std::string read_gzip(const char* path) {
    char command[1024];
    std::snprintf(command, sizeof(command), "gzip -dc '%s'", path);
    std::string out;
    FILE* pipe = ::popen(command, "r");
    if (pipe == nullptr) {
        return out;
    }
    char buffer[1 << 16];
    while (true) {
        const std::size_t read = std::fread(buffer, 1, sizeof(buffer), pipe);
        if (read == 0) {
            break;
        }
        out.append(buffer, read);
    }
    ::pclose(pipe);
    return out;
}

}

int main(int argc, char** argv) {
    if (argc < 3) {
        std::fprintf(stderr,
                     "usage: wiki_category <page.sql.gz> <categorylinks.sql.gz> [root category]\n"
                     "  without root category prints the largest categories\n");
        return 1;
    }
    const char* page_path = argv[1];
    const char* links_path = argv[2];


    std::fprintf(stderr, "reading %s...\n", page_path);
    const std::string page_data = read_gzip(page_path);
    std::fprintf(stderr, "  uncompressed: %.1f MB\n", static_cast<double>(page_data.size()) / 1e6);

    struct PageMeta {
        std::uint32_t namespace_id = 0;
        std::string title;
    };
    std::unordered_map<std::uint32_t, PageMeta> pages;
    pages.reserve(1'500'000);
    ir::parse_page_dump(page_data.data(), page_data.size(), [&](const ir::PageRecord& record) {
        pages[record.id] = PageMeta{record.namespace_id,
                                    std::string(record.title.data(), record.title.size())};
    });
    std::fprintf(stderr, "  pages: %zu\n", pages.size());


    std::fprintf(stderr, "reading %s...\n", links_path);
    const std::string links_data = read_gzip(links_path);
    std::fprintf(stderr, "  uncompressed: %.1f MB\n", static_cast<double>(links_data.size()) / 1e6);

    std::unordered_map<std::string, std::vector<std::uint32_t>> direct;
    std::size_t link_count = 0;
    ir::parse_categorylinks_dump(
        links_data.data(), links_data.size(), [&](const ir::CategoryLink& link) {
            ++link_count;
            direct[std::string(link.category.data(), link.category.size())].push_back(link.page_id);
        });
    std::fprintf(stderr, "  links: %zu, categories: %zu\n", link_count, direct.size());

    if (argc >= 4) {

        char scratch[512];
        const ir::StringView root = ir::normalize_category_title(ir::StringView(argv[3]), scratch,
                                                                 sizeof(scratch));
        std::string root_key(root.data(), root.size());

        std::unordered_set<std::string> visited{root_key};
        std::vector<std::string> queue{root_key};
        std::unordered_set<std::uint32_t> articles;
        std::size_t cats = 0;
        while (!queue.empty()) {
            const std::string current = queue.back();
            queue.pop_back();
            ++cats;
            const auto it = direct.find(current);
            if (it == direct.end()) {
                continue;
            }
            for (const std::uint32_t id : it->second) {
                const auto page = pages.find(id);
                if (page == pages.end()) {
                    continue;
                }
                if (page->second.namespace_id == 0) {
                    articles.insert(id);
                } else if (page->second.namespace_id == 14) {

                    const std::string& raw = page->second.title;
                    const ir::StringView normalized = ir::normalize_category_title(
                        ir::StringView(raw.data(), raw.size()), scratch, sizeof(scratch));
                    const std::string key(normalized.data(), normalized.size());
                    if (visited.insert(key).second) {
                        queue.push_back(key);
                    }
                }
            }
            if (cats % 200 == 0) {
                std::fprintf(stderr, "  cats=%zu queue=%zu articles=%zu\n", cats, queue.size(),
                             articles.size());
            }
        }
        std::printf("root=%s\ncategories=%zu\narticles=%zu\n", root_key.c_str(), cats,
                    articles.size());
        return 0;
    }


    std::vector<std::pair<std::size_t, std::string>> sizes;
    sizes.reserve(direct.size());
    for (const auto& [category, members] : direct) {
        std::size_t only_articles = 0;
        for (const std::uint32_t id : members) {
            const auto page = pages.find(id);
            if (page != pages.end() && page->second.namespace_id == 0) {
                ++only_articles;
            }
        }
        sizes.emplace_back(only_articles, category);
    }
    std::sort(sizes.begin(), sizes.end(), std::greater<>());
    for (std::size_t i = 0; i < sizes.size() && i < 40; ++i) {
        std::printf("%6zu  %s\n", sizes[i].first, sizes[i].second.c_str());
    }
    return 0;
}
