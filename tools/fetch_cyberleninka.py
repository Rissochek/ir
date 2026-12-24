#!/usr/bin/env python3
"""Выкачка рубрики «Экономика и бизнес» КиберЛенинки.

Цель — около 100 тысяч длинных русских статей, чтобы несжатый индекс
перешёл 500 МБ. Каталог рубрики — 28 тысяч страниц; короткие заметки
и тексты без кириллицы пропускаются.

Повторный запуск продолжает с той страницы каталога, на которой остановились.
Уже записанные URL читаются из JSONL и не качаются снова.

Сырой HTML кладётся в MongoDB (лаба 02: url, html, source, unix timestamp),
чистый текст — в JSONL для индексатора.

    python3 tools/fetch_cyberleninka.py --out corpus/econ/cyberleninka.jsonl \
        --state corpus/econ/cyberleninka_state.json --target 100000 --rps 5
"""
from __future__ import annotations

import argparse
import hashlib
import html
import json
import os
import queue
import re
import sys
import threading
import time
import urllib.error
import urllib.parse
import urllib.request
from concurrent.futures import ThreadPoolExecutor, as_completed
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))


def log(message: str) -> None:
    print(f"{time.strftime('%Y-%m-%d %H:%M:%S')} {message}", flush=True)

BASE = "https://cyberleninka.ru"
CATALOG = BASE + "/article/c/economics-and-business"


USER_AGENT = (
    "Mozilla/5.0 (Macintosh; Intel Mac OS X 10_15_7) "
    "AppleWebKit/537.36 (KHTML, like Gecko) Chrome/131.0.0.0 Safari/537.36"
)
BROWSER_HEADERS = {
    "User-Agent": USER_AGENT,
    "Accept": "text/html,application/xhtml+xml,application/xml;q=0.9,*/*;q=0.8",
    "Accept-Language": "ru,en;q=0.8",
    "Referer": "https://cyberleninka.ru/article/c/economics-and-business",
}
ID_BASE = 300_000_000

RE_ARTICLE = re.compile(r'href="(/article/n/[^"#?]+)"')
RE_HEADLINE = re.compile(r'itemprop="headline">(.*?)</i>', re.S)
RE_P = re.compile(r"<p[^>]*>(.*?)</p>", re.S)
RE_TAG = re.compile(r"<[^>]+>")
RE_SENTINEL_TOKEN = re.compile(r'name="challenge"\s+value="([^"]+)"')
RE_SENTINEL_DIFF = re.compile(r'data-difficulty="(\d+)"')
SENTINEL_LOCK = threading.Lock()


class Rate:
    """Общий предел запросов к одному сайту, общий для всех потоков."""

    def __init__(self, per_second: float):
        self.interval = 1.0 / per_second if per_second > 0 else 0.0
        self.target = self.interval
        self._lock = threading.Lock()
        self._next = 0.0

    def wait(self) -> None:
        if self.interval <= 0:
            return
        with self._lock:
            now = time.monotonic()
            delay = self._next - now
            self._next = max(now, self._next) + self.interval
        if delay > 0:
            time.sleep(delay)

    def slow_down(self) -> None:
        """Сайт ответил 429: временно режем темп, не ниже одного запроса в две секунды."""
        with self._lock:
            self.interval = min(max(self.interval, self.target) * 1.5, 2.0)

    def relax(self) -> None:
        """Удачные ответы возвращают темп к заданному, а не оставляют его навсегда низким."""
        with self._lock:
            if self.interval > self.target:
                self.interval = max(self.target, self.interval * 0.9)


def clean(fragment: str) -> str:
    text = RE_TAG.sub(" ", fragment)
    text = html.unescape(text).replace("\xa0", " ")
    return re.sub(r"\s+", " ", text).strip()


def cyrillic_ratio(text: str) -> float:
    letters = [ch for ch in text if ch.isalpha()]
    if not letters:
        return 0.0
    cyr = sum(1 for ch in letters if "\u0400" <= ch <= "\u04ff")
    return cyr / len(letters)


def parse_article(page: str) -> tuple[str, str] | None:
    title_match = RE_HEADLINE.search(page)
    title = clean(title_match.group(1)) if title_match else ""
    start = page.find('itemprop="articleBody"')
    if start < 0:
        return None
    chunk = page[start : start + 500_000]
    paragraphs = [clean(p) for p in RE_P.findall(chunk)]
    paragraphs = [p for p in paragraphs if len(p) >= 40]
    if not paragraphs:
        return None
    return title, "\n".join(paragraphs)


def make_opener() -> urllib.request.OpenerDirector:
    return urllib.request.build_opener(urllib.request.HTTPCookieProcessor())


def solve_pow(token: str, difficulty: int) -> str:
    full_bytes, remainder = divmod(difficulty, 8)
    nonce = 0
    while True:
        digest = hashlib.sha256(f"{token}{nonce}".encode("utf-8")).digest()
        if all(byte == 0 for byte in digest[:full_bytes]) and (
            remainder == 0 or (digest[full_bytes] >> (8 - remainder)) == 0
        ):
            return str(nonce)
        nonce += 1


def fetch(
    url: str,
    timeout: float,
    rate: Rate,
    opener: urllib.request.OpenerDirector,
) -> tuple[int, str]:
    rate.wait()
    request = urllib.request.Request(url, headers=BROWSER_HEADERS)
    try:
        with opener.open(request, timeout=timeout) as response:
            charset = response.headers.get_content_charset() or "utf-8"
            return response.status, response.read().decode(charset, "replace")
    except urllib.error.HTTPError as error:
        if error.code == 403:
            body = error.read().decode("utf-8", "replace")
            token_match = RE_SENTINEL_TOKEN.search(body)
            diff_match = RE_SENTINEL_DIFF.search(body)
            if "/.sentinel/verify" in body and token_match and diff_match:
                token = token_match.group(1)
                difficulty = int(diff_match.group(1))
                with SENTINEL_LOCK:
                    nonce = solve_pow(token, difficulty)
                    payload = urllib.parse.urlencode(
                        {"challenge": token, "nonce": nonce}
                    ).encode("utf-8")
                    verify_req = urllib.request.Request(
                        BASE + "/.sentinel/verify",
                        data=payload,
                        headers={
                            **BROWSER_HEADERS,
                            "Referer": url,
                            "Origin": BASE,
                        },
                    )
                    rate.wait()
                    try:
                        with opener.open(verify_req, timeout=timeout) as verify_resp:
                            charset = verify_resp.headers.get_content_charset() or "utf-8"
                            log(
                                f"пройдена проверка браузера "
                                f"(difficulty={difficulty}, nonce={nonce})"
                            )
                            return (
                                verify_resp.status,
                                verify_resp.read().decode(charset, "replace"),
                            )
                    except urllib.error.HTTPError as verify_err:
                        return verify_err.code, ""
                    except (urllib.error.URLError, TimeoutError, OSError):
                        return 0, ""
        return error.code, ""
    except (urllib.error.URLError, TimeoutError, OSError):
        return 0, ""


def catalog_urls(page_html: str) -> list[str]:
    seen: list[str] = []
    known: set[str] = set()
    for match in RE_ARTICLE.finditer(page_html):
        path = match.group(1)
        if path in known:
            continue
        known.add(path)
        seen.append(BASE + path)
    return seen


def load_done(path: Path) -> tuple[set[str], int]:
    urls: set[str] = set()
    next_id = ID_BASE
    if not path.exists():
        return urls, next_id
    with path.open(encoding="utf-8") as handle:
        for line in handle:
            if not line.strip():
                continue
            record = json.loads(line)
            urls.add(record["url"])
            next_id = max(next_id, int(record["id"]) + 1)
    return urls, next_id


def load_state(path: Path) -> int:
    if not path.exists():
        return 1
    return int(json.loads(path.read_text(encoding="utf-8")).get("page", 1))


def save_state(path: Path, page: int, accepted: int) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    tmp = path.with_suffix(".tmp")
    tmp.write_text(
        json.dumps({"page": page, "accepted": accepted}, ensure_ascii=False),
        encoding="utf-8",
    )
    os.replace(tmp, path)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", required=True)
    parser.add_argument("--state", required=True)
    parser.add_argument("--target", type=int, default=100_000)
    parser.add_argument("--min-words", type=int, default=1200)
    parser.add_argument("--rps", type=float, default=5.0)
    parser.add_argument("--workers", type=int, default=8)
    parser.add_argument("--max-page", type=int, default=28_828)
    parser.add_argument("--timeout", type=float, default=30.0)
    parser.add_argument("--mongo", default="mongodb://localhost:27017")
    parser.add_argument("--db", default="ir_econ")
    args = parser.parse_args()

    out_path = Path(args.out)
    state_path = Path(args.state)
    out_path.parent.mkdir(parents=True, exist_ok=True)

    from robot.store import Store

    store = Store({"uri": args.mongo, "name": args.db})
    if not store.ping():
        log("MongoDB недоступна")
        return 1

    done, next_id = load_done(out_path)
    page = load_state(state_path)
    accepted = len(done)
    log(
        f"старт: уже {accepted} документов, каталог со страницы {page}, "
        f"цель {args.target}, {args.rps} запр/с"
    )
    if accepted >= args.target:
        log("цель уже достигнута")
        return 0

    rate = Rate(args.rps)
    mongo_queue: queue.Queue[tuple[str, str] | None] = queue.Queue(maxsize=300)

    def write_mongo() -> None:
        while True:
            item = mongo_queue.get()
            if item is None:
                mongo_queue.task_done()
                return
            url, page_html = item
            try:
                digest = hashlib.sha256(page_html.encode("utf-8", "replace")).hexdigest()
                store.save_document(url, page_html, "cyberleninka.ru", digest)
            except Exception:
                with lock:
                    stats["errors"] += 1
            finally:
                mongo_queue.task_done()

    mongo_thread = threading.Thread(target=write_mongo, daemon=True)
    mongo_thread.start()
    lock = threading.Lock()
    stats = {"short": 0, "lang": 0, "empty": 0, "errors": 0, "accepted": accepted, "last_status": 0}
    stop = threading.Event()
    started = time.time()

    def take_id() -> int:
        nonlocal next_id
        value = next_id
        next_id += 1
        return value

    def handle(url: str) -> None:
        if stop.is_set():
            return
        try:
            status, page_html = fetch(url, args.timeout, rate, opener)
        except Exception:
            with lock:
                stats["errors"] += 1
            return
        if status == 429:
            rate.slow_down()
            time.sleep(3)
            status, page_html = fetch(url, args.timeout, rate, opener)
        elif status == 200:
            rate.relax()
        if status != 200 or not page_html:
            with lock:
                stats["errors"] += 1
                stats["last_status"] = status
            return
        parsed = parse_article(page_html)
        if parsed is None:
            with lock:
                stats["empty"] += 1
            return
        title, text = parsed
        words = text.split()
        if len(words) < args.min_words:
            with lock:
                stats["short"] += 1
            return
        if cyrillic_ratio(text) < 0.55:
            with lock:
                stats["lang"] += 1
            return
        with lock:
            if stats["accepted"] >= args.target or url in done:
                return
            doc_id = take_id()
            done.add(url)
            stats["accepted"] += 1
            record = {
                "id": doc_id,
                "url": url,
                "title": title,
                "text": text,
                "source": "cyberleninka.ru",
            }
            with out_path.open("a", encoding="utf-8") as handle:
                handle.write(json.dumps(record, ensure_ascii=False) + "\n")
            current = stats["accepted"]
        mongo_queue.put((url, page_html))
        if current >= args.target:
            stop.set()

    opener = make_opener()
    catalog_waits = (60, 180, 300, 600)
    catalog_failures = 0

    with ThreadPoolExecutor(max_workers=args.workers) as pool:
        in_flight: set = set()
        empty_pages = 0
        while page <= args.max_page and not stop.is_set():
            status, catalog_html = fetch(
                CATALOG if page == 1 else f"{CATALOG}/{page}",
                args.timeout,
                rate,
                opener,
            )
            if status != 200:
                wait = catalog_waits[min(catalog_failures, len(catalog_waits) - 1)]
                catalog_failures += 1
                log(f"каталог {page}: HTTP {status}, повтор через {wait // 60} мин")
                time.sleep(wait)
                continue
            catalog_failures = 0
            found = catalog_urls(catalog_html)
            if not found:
                empty_pages += 1
                if empty_pages >= 5:
                    log(f"пять пустых страниц подряд, стоп на {page}")
                    break
                page += 1
                continue
            empty_pages = 0
            urls = [url for url in found if url not in done]
            page_flights = []
            for url in urls:
                if stop.is_set():
                    break
                future = pool.submit(handle, url)
                in_flight.add(future)
                page_flights.append(future)
            for future in page_flights:
                in_flight.discard(future)
                future.result()
            page += 1
            save_state(state_path, page, stats["accepted"])
            time.sleep(20)
            elapsed = max(time.time() - started, 0.1)
            log(
                f"страница {page - 1} принято {stats['accepted']} "
                f"короткие {stats['short']} не_русский {stats['lang']} "
                f"пустые {stats['empty']} ошибки {stats['errors']} "
                f"последний_http {stats['last_status']} "
                f"{stats['accepted'] / elapsed:.2f} док/с"
            )
        for future in as_completed(in_flight):
            future.result()

    save_state(state_path, page, stats["accepted"])
    mongo_queue.put(None)
    mongo_thread.join()
    store.close()
    log(f"стоп: принято {stats['accepted']}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
