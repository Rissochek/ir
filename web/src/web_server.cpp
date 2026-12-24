#include "web_server.hpp"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cstdio>
#include <cstring>
#include <sstream>

namespace ir {
namespace {

std::string to_hex(unsigned char value) {
    const char digits[] = "0123456789ABCDEF";
    std::string result;
    result.push_back(digits[(value >> 4) & 0x0F]);
    result.push_back(digits[value & 0x0F]);
    return result;
}

int hex_value(char symbol) {
    if (symbol >= '0' && symbol <= '9') return symbol - '0';
    if (symbol >= 'a' && symbol <= 'f') return symbol - 'a' + 10;
    if (symbol >= 'A' && symbol <= 'F') return symbol - 'A' + 10;
    return -1;
}


std::string http_response(int status, const char* status_text, const std::string& body) {
    std::ostringstream out;
    out << "HTTP/1.1 " << status << ' ' << status_text << "\r\n"
        << "Content-Type: text/html; charset=utf-8\r\n"
        << "Content-Length: " << body.size() << "\r\n"
        << "Connection: close\r\n"
        << "\r\n"
        << body;
    return out.str();
}

std::string render_error_page(const std::string& message) {
    std::string body =
        "<!doctype html><html lang=\"ru\"><head><meta charset=\"utf-8\">"
        "<title>Ошибка</title></head><body><h1>Ошибка</h1><p>" +
        html_escape(message) +
        "</p><p><a href=\"/\">На главную</a></p></body></html>";
    return body;
}

const char* kPageStyle =
    "<style>"
    "body{font-family:-apple-system,Segoe UI,Roboto,sans-serif;max-width:960px;"
    "margin:2rem auto;padding:0 1rem;color:#1b1b1b;line-height:1.5}"
    "form{margin:1.5rem 0}"
    "input[name=q]{width:70%;padding:.55rem .7rem;font-size:1rem;"
    "border:1px solid #bbb;border-radius:6px}"
    "button{padding:.55rem 1rem;font-size:1rem;border:0;border-radius:6px;"
    "background:#1f6feb;color:#fff;cursor:pointer}"
    "ol{padding-left:1.4rem}li{margin:.6rem 0}"
    ".meta{color:#666;font-size:.85rem}"
    ".syntax{background:#f6f8fa;padding:.8rem 1rem;border-radius:6px;font-size:.9rem}"
    "a{color:#1f6feb;text-decoration:none}a:hover{text-decoration:underline}"
    ".pager{margin-top:1.5rem;display:flex;gap:1rem}"
    "</style>";

std::string render_head(const std::string& title) {
    return "<!doctype html><html lang=\"ru\"><head><meta charset=\"utf-8\">"
           "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">"
           "<title>" + html_escape(title) + "</title>" + kPageStyle + "</head><body>";
}

std::string render_form(const std::string& query) {
    return "<form method=\"get\" action=\"/search\">"
           "<input type=\"text\" name=\"q\" value=\"" + html_escape(query) +
           "\" placeholder=\"например: инфляция AND NOT спорт\" autofocus>"
           " <button type=\"submit\">Найти</button></form>";
}

std::string render_syntax_hint() {
    return "<div class=\"syntax\"><b>Синтаксис:</b> "
           "<code>инфляция бюджет</code> — нечёткий запрос, порядок по TF-IDF; "
           "<code>инфляция && бюджет</code> или <code>AND</code> — оба терма; "
           "<code>инфляция || бюджет</code> или <code>OR</code> — любой; "
           "<code>NOT спорт</code> и <code>!</code> — исключить; "
           "<code>(инфляция OR бюджет) AND NOT спорт</code> — скобки. "
           "Запрос с операторами сначала отбирается булево, затем упорядочивается по TF-IDF. "
           "Кавычки требуют совместного присутствия слов, без проверки порядка.</div>";
}

}

std::string url_decode(const std::string& text) {
    std::string result;
    result.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char symbol = text[i];
        if (symbol == '+') {
            result.push_back(' ');
            continue;
        }
        if (symbol == '%' && i + 2 < text.size()) {
            const int high = hex_value(text[i + 1]);
            const int low = hex_value(text[i + 2]);
            if (high >= 0 && low >= 0) {
                result.push_back(static_cast<char>((high << 4) | low));
                i += 2;
                continue;
            }
        }
        result.push_back(symbol);
    }
    return result;
}

std::string url_encode(const std::string& text) {
    std::string result;
    result.reserve(text.size());
    for (const char symbol : text) {
        const auto byte = static_cast<unsigned char>(symbol);
        const bool safe = (byte >= 'A' && byte <= 'Z') || (byte >= 'a' && byte <= 'z') ||
                          (byte >= '0' && byte <= '9') || byte == '-' || byte == '_' ||
                          byte == '.' || byte == '~';
        if (safe) {
            result.push_back(symbol);
        } else {
            result += '%' + to_hex(byte);
        }
    }
    return result;
}

std::string html_escape(const std::string& text) {
    std::string result;
    result.reserve(text.size() + text.size() / 8);
    for (const char symbol : text) {
        switch (symbol) {
            case '&': result += "&amp;"; break;
            case '<': result += "&lt;"; break;
            case '>': result += "&gt;"; break;
            case '"': result += "&quot;"; break;
            case '\'': result += "&#39;"; break;
            default: result.push_back(symbol); break;
        }
    }
    return result;
}

std::string form_value(const std::string& body, const std::string& key) {
    const std::string pattern = key + "=";
    std::size_t position = 0;
    while ((position = body.find(pattern, position)) != std::string::npos) {


        const bool at_start = position == 0 || body[position - 1] == '&';
        if (at_start) {
            const std::size_t value_start = position + pattern.size();
            const std::size_t value_end = body.find('&', value_start);
            const std::string raw =
                value_end == std::string::npos ? body.substr(value_start)
                                               : body.substr(value_start, value_end - value_start);
            return url_decode(raw);
        }
        position += pattern.size();
    }
    return {};
}

std::string render_results_page(const DiskIndexReader& index, const std::string& query,
                                const BooleanSearcher& bool_searcher, const TfIdfRanker& ranker,
                                std::size_t page, std::size_t page_size) {
    std::string body = render_head(query.empty() ? "Поиск" : "Поиск: " + query);
    body += "<h1>Поиск по корпусу</h1>";
    body += render_form(query);
    body += render_syntax_hint();
    if (query.empty()) {
        body += "<p>Введите запрос, чтобы увидеть результаты.</p>";
        body += "</body></html>";
        return body;
    }


    const bool has_operators =
        query_has_operators(StringView(query.data(), query.size()));

    body += "<h2>Результаты</h2>";
    const RankedResult result = ranker.search(StringView(query.data(), query.size()), 0);
    if (!result.ok) {
        body += "<p><b>Ошибка запроса:</b> " + html_escape(result.error) + "</p>";
        body += "</body></html>";
        return body;
    }
    const std::size_t total = result.hits.size();
    if (has_operators) {
        body += "<p class=\"meta\">Булев поиск, упорядочено по TF-IDF: " + std::to_string(total) +
                " документов, " + std::to_string(result.postings_read) + " постингов, " +
                std::to_string(result.seconds * 1000.0) + " мс</p>";
    } else {
        body += "<p class=\"meta\">Ранжирование TF-IDF: " + std::to_string(total) +
                " документов, " + std::to_string(result.postings_read) + " постингов, " +
                std::to_string(result.seconds * 1000.0) + " мс</p>";
    }
    (void)bool_searcher;

    if (total == 0) {
        body += "<p>Ничего не найдено.</p></body></html>";
        return body;
    }

    const std::size_t pages = (total + page_size - 1) / page_size;
    const std::size_t first = page * page_size;
    body += "<ol start=\"" + std::to_string(first + 1) + "\">";
    const std::size_t last = std::min(first + page_size, total);
    for (std::size_t i = first; i < last; ++i) {
        const RankedHit& hit = result.hits[i];
        char score[32];
        std::snprintf(score, sizeof(score), "%.4f", hit.score);
        body += "<li><a href=\"" + html_escape(hit.url) + "\">" + html_escape(hit.title) +
                "</a><div class=\"meta\">" + html_escape(hit.url) + " &middot; score " + score +
                "</div></li>";
    }
    body += "</ol>";


    body += "<div class=\"pager\">";
    if (page > 0) {
        body += "<a href=\"/search?q=" + url_encode(query) + "&page=" + std::to_string(page - 1) +
                "\">&larr; предыдущие " + std::to_string(page_size) + "</a>";
    }
    if (page + 1 < pages) {
        body += "<a href=\"/search?q=" + url_encode(query) + "&page=" + std::to_string(page + 1) +
                "\">следующие " + std::to_string(page_size) + " &rarr;</a>";
    }
    body += "<span class=\"meta\">страница " + std::to_string(page + 1) + " из " +
            std::to_string(pages) + "</span></div>";
    body += "</body></html>";
    return body;
}

int serve_web(const WebOptions& options, unsigned short port) {
    DiskIndexReader index;
    if (!index.open(options.index_dir.c_str())) {
        std::fprintf(stderr, "не удалось открыть индекс: %s\n", options.index_dir.c_str());
        return 1;
    }
    TokenizerOptions tokenizer_options;
    tokenizer_options.stem = options.stem;
    const BooleanSearcher bool_searcher(index, tokenizer_options);
    const TfIdfRanker ranker(index, tokenizer_options);

    const int server = ::socket(AF_INET, SOCK_STREAM, 0);
    if (server < 0) {
        std::perror("socket");
        return 1;
    }
    int enable = 1;
    ::setsockopt(server, SOL_SOCKET, SO_REUSEADDR, &enable, sizeof(enable));
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = htons(port);
    if (::bind(server, reinterpret_cast<sockaddr*>(&address), sizeof(address)) < 0) {
        std::perror("bind");
        ::close(server);
        return 1;
    }
    if (::listen(server, 16) < 0) {
        std::perror("listen");
        ::close(server);
        return 1;
    }
    std::printf("веб-поиск: http://127.0.0.1:%u/  (индекс %s, документов %u)\n", port,
                options.index_dir.c_str(), index.stats().doc_count);
    std::fflush(stdout);

    while (true) {
        const int client = ::accept(server, nullptr, nullptr);
        if (client < 0) {
            continue;
        }
        char buffer[8192] = {};
        const ssize_t received = ::recv(client, buffer, sizeof(buffer) - 1, 0);
        if (received <= 0) {
            ::close(client);
            continue;
        }

        std::string request(buffer, static_cast<std::size_t>(received));
        const std::size_t line_end = request.find("\r\n");
        const std::string line = request.substr(0, line_end == std::string::npos ? request.size()
                                                                                 : line_end);
        const std::size_t first_space = line.find(' ');
        const std::size_t second_space = line.find(' ', first_space + 1);
        std::string target = "/";
        if (first_space != std::string::npos && second_space != std::string::npos) {
            target = line.substr(first_space + 1, second_space - first_space - 1);
        }

        std::string body;
        int status = 200;
        const char* status_text = "OK";
        const std::size_t question = target.find('?');
        const std::string path = question == std::string::npos ? target : target.substr(0, question);
        const std::string query_string =
            question == std::string::npos ? std::string() : target.substr(question + 1);

        if (path == "/" || path == "/index.html") {
            body = render_head("Поиск по корпусу");
            body += "<h1>Поиск по корпусу</h1>";
            body += render_form("");
            body += render_syntax_hint();
            body += "<p class=\"meta\">Документов в индексе: " +
                    std::to_string(index.stats().doc_count) + ", термов: " +
                    std::to_string(index.stats().term_count) + "</p></body></html>";
        } else if (path == "/search") {
            const std::string query = form_value(query_string, "q");
            std::size_t page = 0;
            const std::string page_text = form_value(query_string, "page");
            if (!page_text.empty()) {
                try {
                    page = static_cast<std::size_t>(std::stoul(page_text));
                } catch (...) {
                    page = 0;
                }
            }
            body = render_results_page(index, query, bool_searcher, ranker, page,
                                       options.page_size);
        } else if (path == "/favicon.ico") {
            body.clear();
            status = 204;
            status_text = "No Content";
        } else {
            status = 404;
            status_text = "Not Found";
            body = render_error_page("Страница не найдена: " + path);
        }

        const std::string response = http_response(status, status_text, body);
        std::size_t sent = 0;
        while (sent < response.size()) {
            const ssize_t written =
                ::send(client, response.data() + sent, response.size() - sent, 0);
            if (written <= 0) {
                break;
            }
            sent += static_cast<std::size_t>(written);
        }
        ::close(client);
    }

    ::close(server);
    return 0;
}

}
