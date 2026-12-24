#include <sys/stat.h>

#include <cerrno>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace {

std::string read_all(std::FILE* file) {
    std::string content;
    char buffer[1 << 16];
    while (true) {
        const std::size_t read = std::fread(buffer, 1, sizeof(buffer), file);
        if (read == 0) {
            break;
        }
        content.append(buffer, read);
    }
    return content;
}


bool starts_with(const std::string& text, std::size_t position, const char* needle) {
    const std::size_t length = std::strlen(needle);
    return position + length <= text.size() &&
           std::memcmp(text.data() + position, needle, length) == 0;
}


std::size_t skip_until(const std::string& text, std::size_t position, const char* close) {
    const std::size_t found = text.find(close, position);
    return found == std::string::npos ? text.size() : found + std::strlen(close);
}

struct Span {
    std::size_t begin;
    std::size_t end;
};


std::string wikitext_to_text(const std::string& source) {
    std::string out;
    out.reserve(source.size() / 2);


    const char* skip_prefixes[] = {"Файл:", "File:", "Изображение:", "Image:",
                                   "Категория:", "Category:"};

    std::size_t position = 0;
    bool line_start = true;
    while (position < source.size()) {
        const char symbol = source[position];


        if (starts_with(source, position, "<!--")) {
            position = skip_until(source, position + 4, "-->");
            continue;
        }
        if (starts_with(source, position, "<ref")) {
            const std::size_t close = source.find('>', position);
            if (close != std::string::npos && source[close - 1] == '/') {
                position = close + 1;
            } else {
                position = skip_until(source, close, "</ref>");
            }
            continue;
        }

        if (starts_with(source, position, "{|")) {
            position = skip_until(source, position + 2, "|}");
            continue;
        }
        if (starts_with(source, position, "{{")) {
            int depth = 0;
            while (position < source.size()) {
                if (starts_with(source, position, "{{")) {
                    ++depth;
                    position += 2;
                } else if (starts_with(source, position, "}}")) {
                    --depth;
                    position += 2;
                    if (depth <= 0) {
                        break;
                    }
                } else {
                    ++position;
                }
            }
            continue;
        }

        if (starts_with(source, position, "[[")) {
            const std::size_t close = source.find("]]", position + 2);
            if (close == std::string::npos) {
                position += 2;
                continue;
            }
            const std::string inner = source.substr(position + 2, close - position - 2);
            bool service = false;
            for (const char* prefix : skip_prefixes) {
                const std::size_t length = std::strlen(prefix);
                if (inner.size() >= length && inner.compare(0, length, prefix) == 0) {
                    service = true;
                    break;
                }
            }
            if (!service) {
                const std::size_t pipe = inner.find('|');
                const std::string label =
                    pipe == std::string::npos ? inner : inner.substr(pipe + 1);

                const std::size_t colon = label.find(':');
                const bool interwiki =
                    colon != std::string::npos && colon <= 3 && label.find(' ') == std::string::npos;
                if (!interwiki) {
                    out.append(label);
                }
            }
            position = close + 2;
            continue;
        }

        if (symbol == '[') {
            const std::size_t close = source.find(']', position);
            if (close != std::string::npos) {
                const std::string inner = source.substr(position + 1, close - position - 1);
                const bool url = inner.compare(0, 4, "http") == 0;
                if (url) {
                    const std::size_t space = inner.find(' ');
                    if (space != std::string::npos) {
                        out.append(inner.substr(space + 1));
                    }
                    position = close + 1;
                    continue;
                }
            }
        }

        if (symbol == '<') {
            const std::size_t close = source.find('>', position);
            if (close != std::string::npos) {
                position = close + 1;
                continue;
            }
        }

        if (line_start && symbol == '=') {
            std::size_t end = position;
            while (end < source.size() && (source[end] == '=' || source[end] == ' ')) {
                ++end;
            }
            if (end < source.size()) {
                const std::size_t line_end = source.find('\n', end);
                std::size_t text_end = line_end == std::string::npos ? source.size() : line_end;
                while (text_end > end && (source[text_end - 1] == '=' || source[text_end - 1] == ' ')) {
                    --text_end;
                }
                out.append(source, end, text_end - end);
                out.push_back('\n');
                position = line_end == std::string::npos ? source.size() : line_end + 1;
                line_start = true;
                continue;
            }
        }

        if (symbol == '\'') {
            std::size_t end = position;
            while (end < source.size() && source[end] == '\'') {
                ++end;
            }
            position = end;
            continue;
        }

        if (line_start && (symbol == '*' || symbol == '#' || symbol == ':' || symbol == ';')) {
            while (position < source.size() &&
                   (source[position] == '*' || source[position] == '#' ||
                    source[position] == ':' || source[position] == ';')) {
                ++position;
            }
            continue;
        }
        if (symbol == '\n') {
            out.push_back('\n');
            line_start = true;
            ++position;
            continue;
        }
        out.push_back(symbol);
        line_start = false;
        ++position;
    }


    std::string compact;
    compact.reserve(out.size());
    bool pending_space = false;
    int newlines = 0;
    for (const char symbol : out) {
        if (symbol == ' ' || symbol == '\t') {
            pending_space = true;
            continue;
        }
        if (symbol == '\n') {
            ++newlines;
            pending_space = false;
            continue;
        }
        if (newlines > 0) {
            compact.push_back('\n');
            newlines = 0;
        } else if (pending_space && !compact.empty()) {
            compact.push_back(' ');
        }
        pending_space = false;
        compact.push_back(symbol);
    }
    return compact;
}


void append_json_string(std::string& out, const std::string& value) {
    out.push_back('"');
    for (const char symbol : value) {
        const auto byte = static_cast<unsigned char>(symbol);
        switch (symbol) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (byte < 0x20) {
                    char escape[8];
                    std::snprintf(escape, sizeof(escape), "\\u%04X", byte);
                    out += escape;
                } else {
                    out.push_back(symbol);
                }
                break;
        }
    }
    out.push_back('"');
}

std::string xml_unescape(const std::string& text) {
    std::string out;
    out.reserve(text.size());
    std::size_t position = 0;
    while (position < text.size()) {
        if (text[position] == '&') {
            const std::size_t semicolon = text.find(';', position);
            if (semicolon != std::string::npos && semicolon - position <= 10) {
                const std::string entity = text.substr(position + 1, semicolon - position - 1);
                if (entity == "amp") { out.push_back('&'); position = semicolon + 1; continue; }
                if (entity == "lt") { out.push_back('<'); position = semicolon + 1; continue; }
                if (entity == "gt") { out.push_back('>'); position = semicolon + 1; continue; }
                if (entity == "quot") { out.push_back('"'); position = semicolon + 1; continue; }
                if (entity == "apos") { out.push_back('\''); position = semicolon + 1; continue; }
                if (entity == "nbsp") { out.push_back(' '); position = semicolon + 1; continue; }
                if (!entity.empty() && entity[0] == '#') {
                    const bool hex = entity.size() > 1 && (entity[1] == 'x' || entity[1] == 'X');
                    const long code = std::strtol(entity.c_str() + (hex ? 2 : 1), nullptr, hex ? 16 : 10);
                    if (code > 0 && code < 0x110000) {

                        if (code < 0x80) {
                            out.push_back(static_cast<char>(code));
                        } else if (code < 0x800) {
                            out.push_back(static_cast<char>(0xC0 | (code >> 6)));
                            out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
                        } else if (code < 0x10000) {
                            out.push_back(static_cast<char>(0xE0 | (code >> 12)));
                            out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
                            out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
                        } else {
                            out.push_back(static_cast<char>(0xF0 | (code >> 18)));
                            out.push_back(static_cast<char>(0x80 | ((code >> 12) & 0x3F)));
                            out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
                            out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
                        }
                        position = semicolon + 1;
                        continue;
                    }
                }
            }
        }
        out.push_back(text[position]);
        ++position;
    }
    return out;
}


struct Page {
    unsigned long long id = 0;
    std::string title;
    std::string text;
    bool redirect = false;
    bool complete = false;
};

unsigned long long parse_id(const std::string& block, std::size_t from) {
    const std::size_t open = block.find("<id>", from);
    if (open == std::string::npos) {
        return 0;
    }
    const std::size_t close = block.find("</id>", open);
    if (close == std::string::npos) {
        return 0;
    }
    return std::strtoull(block.c_str() + open + 4, nullptr, 10);
}

std::string parse_tag(const std::string& block, const char* open, const char* close) {
    const std::size_t begin = block.find(open);
    if (begin == std::string::npos) {
        return {};
    }
    const std::size_t text_begin = begin + std::strlen(open);

    std::size_t content_begin = text_begin;
    if (open[std::strlen(open) - 1] != '>') {
        content_begin = block.find('>', text_begin);
        if (content_begin == std::string::npos) {
            return {};
        }
        ++content_begin;
    }
    const std::size_t end = block.find(close, content_begin);
    if (end == std::string::npos) {
        return {};
    }
    return block.substr(content_begin, end - content_begin);
}

}


const char* const kTopicStems[] = {
    "астроном", "астрофизик", "астрометр", "звезд", "звёзд", "планет",
    "галакт", "туманн", "космонавт", "космологи", "космогони", "космическ",
    "телескоп", "обсерватори", "комет", "астероид", "метеор", "созвезд",
    "сверхнов", "пульсар", "квазар", "экзопланет", "солнечн", "лунн",
    "межзвёздн", "межпланетн", "орбит", "небесн", "зодиак", "планетоход",
    "астронавт", "космодром", "вселенн", "гравитационн", "спектр",
};


const char* const kForeignStems[] = {
    "футбол", "хокке", "чемпионат", "турнир", "клуб", "сборная",
    "фильм", "сериал", "мультфильм", "режиссёр", "актёр", "актрис",
    "альбом", "песня", "группа", "концерт", "премия", "номинант",
    "орден", "медаль", "награжд", "сражени", "война", "губерн",
};


const char* const kEconStems[] = {
    "экономик", "финанс", "налог", "бюджет", "инфляц", "кредит", "банк",
    "инвестиц", "предприят", "рынк", "валют", "акци", "прибыл", "убыт",
    "капитал", "таможен", "пошлин", "безработиц", "зарплат", "заработ",
    "рентабельн", "аудит", "бухгалтер", "страхован", "ипотек", "депозит",
    "облигац", "бирж", "экспорт", "импорт", "тариф", "субсид", "дотац",
    "валовой", "дивиденд", "себестоимост", "макроэкономик", "микроэкономик",
};

const char* const kEconForeignStems[] = {
    "футбол", "хокке", "чемпионат", "фильм", "сериал", "мультфильм",
    "режиссёр", "актёр", "альбом", "песня", "концерт",
};

std::size_t count_stems(const std::string& lower, const char* const* stems,
                        std::size_t count) {
    std::size_t total = 0;
    for (std::size_t i = 0; i < count; ++i) {
        const std::string stem = stems[i];
        std::size_t position = lower.find(stem);
        while (position != std::string::npos) {
            ++total;
            position = lower.find(stem, position + stem.size());
        }
    }
    return total;
}

std::string ascii_lower(const std::string& text) {


    std::string out;
    out.reserve(text.size());
    std::size_t position = 0;
    while (position < text.size()) {
        const auto byte = static_cast<unsigned char>(text[position]);
        if (byte < 0x80) {
            out.push_back(static_cast<char>(std::tolower(byte)));
            ++position;
            continue;
        }

        const bool upper_a = byte == 0xD0 && position + 1 < text.size() &&
                             text[position + 1] >= '\x90' && text[position + 1] <= '\xAF';
        const bool upper_b = byte == 0xD0 && position + 1 < text.size() &&
                             text[position + 1] >= '\x80' && text[position + 1] <= '\x8F';
        if (upper_a) {
            out.push_back(static_cast<char>(0xD0));
            out.push_back(static_cast<char>(text[position + 1] + 0x20));
            position += 2;
            continue;
        }
        if (upper_b) {
            out.push_back(static_cast<char>(0xD1));
            out.push_back(static_cast<char>(text[position + 1] + 0x20));
            position += 2;
            continue;
        }
        out.push_back(text[position]);
        ++position;
    }
    return out;
}

int main(int argc, char** argv) {
    std::string selection_path;
    std::string output_path;
    std::size_t min_chars = 1200;
    double topic_density = 0.0;
    std::string topic = "astro";
    for (int i = 1; i < argc; ++i) {
        const std::string argument = argv[i];
        if (argument == "--selection" && i + 1 < argc) {
            selection_path = argv[++i];
        } else if (argument == "--out" && i + 1 < argc) {
            output_path = argv[++i];
        } else if (argument == "--topic" && i + 1 < argc) {
            topic = argv[++i];
        } else if (argument == "--topic-density" && i + 1 < argc) {
            topic_density = std::strtod(argv[++i], nullptr);
        } else if (argument == "--min-chars" && i + 1 < argc) {
            min_chars = static_cast<std::size_t>(std::strtoul(argv[++i], nullptr, 10));
        } else {
            std::fprintf(stderr, "usage: dump_extract --out FILE [--topic astro|econ] "
                                 "[--selection FILE] [--topic-density D] [--min-chars N]\n");
            return 1;
        }
    }
    if (output_path.empty()) {
        std::fprintf(stderr, "usage: dump_extract --out FILE [--selection FILE] "
                             "[--topic-density D] [--min-chars N]\n");
        return 1;
    }
    const char* const* topic_stems = kTopicStems;
    std::size_t topic_count = sizeof(kTopicStems) / sizeof(kTopicStems[0]);
    const char* const* foreign_stems = kForeignStems;
    std::size_t foreign_count = sizeof(kForeignStems) / sizeof(kForeignStems[0]);
    if (topic == "econ") {
        topic_stems = kEconStems;
        topic_count = sizeof(kEconStems) / sizeof(kEconStems[0]);
        foreign_stems = kEconForeignStems;
        foreign_count = sizeof(kEconForeignStems) / sizeof(kEconForeignStems[0]);
    } else if (topic != "astro") {
        std::fprintf(stderr, "неизвестная тема %s, нужно astro или econ\n", topic.c_str());
        return 1;
    }

    const bool by_topic = topic_density > 0.0;
    if (selection_path.empty() && !by_topic) {
        std::fprintf(stderr, "нужен либо --selection, либо --topic-density\n");
        return 1;
    }


    std::unordered_set<unsigned long long> wanted;
    const bool filter_by_id = !selection_path.empty();
    if (filter_by_id) {
        std::FILE* file = std::fopen(selection_path.c_str(), "rb");
        if (file == nullptr) {
            std::fprintf(stderr, "не открыть %s: %s\n", selection_path.c_str(), std::strerror(errno));
            return 1;
        }
        const std::string content = read_all(file);
        std::fclose(file);
        std::size_t position = 0;
        while (position < content.size()) {
            const std::size_t newline = content.find('\n', position);
            const std::size_t end = newline == std::string::npos ? content.size() : newline;
            wanted.insert(std::strtoull(content.c_str() + position, nullptr, 10));
            position = end + 1;
        }
    }

    std::FILE* out = std::fopen(output_path.c_str(), "wb");
    if (out == nullptr) {
        std::fprintf(stderr, "не открыть %s: %s\n", output_path.c_str(), std::strerror(errno));
        return 1;
    }

    std::string buffer;
    buffer.reserve(1 << 22);
    std::string record;
    record.reserve(1 << 16);
    char chunk[1 << 20];
    std::size_t written = 0;
    std::size_t seen = 0;

    while (true) {
        const std::size_t read = std::fread(chunk, 1, sizeof(chunk), stdin);
        if (read > 0) {
            buffer.append(chunk, read);
        }

        while (true) {
            const std::size_t open = buffer.find("<page>");
            if (open == std::string::npos) {
                buffer.clear();
                break;
            }
            const std::size_t close = buffer.find("</page>", open);
            if (close == std::string::npos) {
                if (open > 0) {
                    buffer.erase(0, open);
                }
                break;
            }
            const std::string block = buffer.substr(open + 6, close - open - 6);
            buffer.erase(0, close + 7);
            ++seen;

            const unsigned long long id = parse_id(block, 0);
            if (filter_by_id && wanted.find(id) == wanted.end()) {
                continue;
            }
            Page page;
            page.id = id;
            page.title = xml_unescape(parse_tag(block, "<title>", "</title>"));
            page.text = parse_tag(block, "<text", "</text>");
            page.redirect = block.find("<redirect") != std::string::npos;
            if (page.redirect || page.text.empty()) {
                continue;
            }
            if (page.title.starts_with("Категория:") || page.title.starts_with("Файл:") ||
                page.title.starts_with("Шаблон:") || page.title.starts_with("Википедия:") ||
                page.title.starts_with("Портал:") || page.title.starts_with("Проект:") ||
                page.title.starts_with("Справка:") || page.title.starts_with("Модуль:")) {
                continue;
            }
            const std::string text = wikitext_to_text(xml_unescape(page.text));
            if (text.size() < min_chars) {
                continue;
            }

            if (by_topic) {
                const std::string lower = ascii_lower(text);
                const std::size_t topic_hits = count_stems(lower, topic_stems, topic_count);


                const double density = static_cast<double>(topic_hits) * 1000.0 /
                                       static_cast<double>(text.size());
                if (density < topic_density) {
                    continue;
                }
                const std::size_t foreign_hits =
                    count_stems(lower, foreign_stems, foreign_count);

                if (foreign_hits > topic_hits) {
                    continue;
                }
            }

            record.clear();
            record += "{\"id\": ";
            record += std::to_string(page.id);
            record += ", \"url\": ";
            std::string url = page.title;
            for (char& symbol : url) {
                if (symbol == ' ') {
                    symbol = '_';
                }
            }
            append_json_string(record, "https://ru.wikipedia.org/wiki/" + url);
            record += ", \"title\": ";
            append_json_string(record, page.title);
            record += ", \"text\": ";
            append_json_string(record, text);
            record += ", \"source\": \"ru.wikipedia.org\"}\n";
            std::fwrite(record.data(), 1, record.size(), out);
            ++written;
            if (written % 5000 == 0) {
                std::fprintf(stderr, "[extract] статей %zu (просмотрено страниц %zu)\n", written,
                             seen);
            }
        }
        if (read == 0) {
            break;
        }
    }

    std::fflush(out);
    std::fclose(out);
    std::fprintf(stderr, "[extract] готово: документов %zu (отобрано id: %zu)\n", written,
                 wanted.size());
    return 0;
}
