"""Локальный тестовый сервер для проверки робота (лаба 02).

Нужен, чтобы показать работу обкачки без интернета и без нагрузки на Википедию:
несколько страниц, ссылки между ними, `robots.txt`, `sitemap.xml`, страница
с изменяемым содержимым и страница, которая отвечает 404.

    python3 robot/test_server.py --port 8765 --root /tmp/ir_site
"""
from __future__ import annotations

import argparse
import http.server
import os
import socketserver
import threading
import time

PAGES = {
    "index.html": """<!doctype html><html><head><meta charset="utf-8"><title>Индекс</title></head>
<body><h1>Тестовый сайт</h1>
<a href="/star.html">Звезда</a>
<a href="/planet.html">Планета</a>
<a href="/galaxy.html">Галактика</a>
<a href="/live.html">Живая страница</a>
<a href="/missing.html">Битая ссылка</a>
</body></html>""",
    "star.html": """<!doctype html><html><head><meta charset="utf-8"><title>Звезда</title></head>
<body><h1>Звезда</h1><p>Звезда — массивный газовый шар.</p>
<a href="/index.html">Назад</a><a href="/planet.html">Планета</a></body></html>""",
    "planet.html": """<!doctype html><html><head><meta charset="utf-8"><title>Планета</title></head>
<body><h1>Планета</h1><p>Планета обращается вокруг звезды.</p>
<a href="/index.html">Назад</a></body></html>""",
    "galaxy.html": """<!doctype html><html><head><meta charset="utf-8"><title>Галактика</title></head>
<body><h1>Галактика</h1><p>Галактика — система из звёзд и газа.</p>
<a href="/index.html">Назад</a></body></html>""",
    "robots.txt": """User-agent: *
Disallow: /private/
Allow: /
""",
    "sitemap.xml": """<?xml version="1.0" encoding="UTF-8"?>
<urlset xmlns="http://www.sitemaps.org/schemas/sitemap/0.9">
  <url><loc>http://127.0.0.1:8765/index.html</loc></url>
  <url><loc>http://127.0.0.1:8765/star.html</loc></url>
  <url><loc>http://127.0.0.1:8765/planet.html</loc></url>
</urlset>""",
}


LIVE_PAGE = """<!doctype html><html><head><meta charset="utf-8"><title>Живая страница</title></head>
<body><p>Версия {version}</p><a href="/index.html">Индекс</a></body></html>"""


def write_site(root: str) -> None:
    os.makedirs(root, exist_ok=True)
    for name, body in PAGES.items():
        with open(os.path.join(root, name), "w", encoding="utf-8") as handle:
            handle.write(body)
    with open(os.path.join(root, "live.html"), "w", encoding="utf-8") as handle:
        handle.write(LIVE_PAGE.format(version=time.time()))


class Handler(http.server.SimpleHTTPRequestHandler):
    def do_GET(self) -> None:
        if self.path.startswith("/live.html"):
            body = LIVE_PAGE.format(version=int(time.time())).encode("utf-8")
            self.send_response(200)
            self.send_header("Content-Type", "text/html; charset=utf-8")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
            return
        if self.path.startswith("/private/"):
            self.send_error(403, "robots.txt запрещает")
            return
        super().do_GET()

    def log_message(self, format: str, *args) -> None:
        print(f"[server] {self.path}", flush=True)


class Server(socketserver.ThreadingTCPServer):
    allow_reuse_address = True


def serve(port: int, root: str, ready: threading.Event | None = None) -> Server:
    handler = lambda *args, **kwargs: Handler(*args, directory=root, **kwargs)
    server = Server(("127.0.0.1", port), handler)
    if ready is not None:
        ready.set()
    return server


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--port", type=int, default=8765)
    parser.add_argument("--root", default="/tmp/ir_site")
    args = parser.parse_args()
    write_site(args.root)
    server = serve(args.port, args.root)
    print(f"[server] http://127.0.0.1:{args.port}/ (root {args.root})", flush=True)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        server.server_close()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
