from __future__ import annotations

import argparse
import hashlib
import queue as thread_queue
import random
import signal
import sys
import threading
import time
import urllib.error
import urllib.parse
import urllib.request
import urllib.robotparser
from dataclasses import dataclass
from pathlib import Path

import yaml

from .normalize import UrlRules, normalize
from .store import Store

DEFAULT_USER_AGENT = "IRLabStudent/1.0 (MAI information-retrieval course lab)"


@dataclass
class SourceSpec:
    name: str
    start_urls: list[str]
    sitemap_urls: list[str]
    delay: float
    rules: UrlRules


class RobotsCache:
    """Кеш robots.txt на хост: повторный парсинг одного домена бессмысленен."""

    def __init__(self, user_agent: str, timeout: float):
        self.user_agent = user_agent
        self.timeout = timeout
        self._cache: dict[str, urllib.robotparser.RobotFileParser | None] = {}
        self._lock = threading.Lock()

    def allowed(self, url: str) -> bool:
        parts = urllib.parse.urlsplit(url)
        origin = f"{parts.scheme}://{parts.netloc}"
        with self._lock:
            if origin in self._cache:
                parser = self._cache[origin]
            else:
                parser = urllib.robotparser.RobotFileParser()
                parser.set_url(origin + "/robots.txt")
                try:
                    request = urllib.request.Request(
                        origin + "/robots.txt", headers={"User-Agent": self.user_agent}
                    )
                    with urllib.request.urlopen(request, timeout=self.timeout) as response:
                        parser.parse(response.read().decode("utf-8", "replace").splitlines())
                except (urllib.error.URLError, TimeoutError, OSError):
                    parser = None
                self._cache[origin] = parser
        if parser is None:
            return True
        return parser.can_fetch(self.user_agent, url)


def content_hash(html: str) -> str:
    return hashlib.sha256(html.encode("utf-8", "replace")).hexdigest()


def extract_links(html: str, base_url: str) -> list[str]:
    """Достаёт ссылки из HTML.

    Полноценный HTML-парсер здесь не нужен и вреден: тегов a с href хватает
    регулярки, а тянуть BeautifulSoup в краулер — лишняя зависимость.
    """
    import re

    pattern = re.compile(r"""<a\b[^>]*?href\s*=\s*(?:"([^"]*)"|'([^']*)'|([^\s>]+))""", re.I)
    links: list[str] = []
    for match in pattern.finditer(html):
        raw = match.group(1) or match.group(2) or match.group(3) or ""
        raw = raw.strip()
        if not raw or raw.startswith(("#", "javascript:", "mailto:", "tel:", "data:")):
            continue
        absolute = urllib.parse.urljoin(base_url, raw)
        links.append(absolute)
    return links


def extract_title(html: str) -> str:
    import html as html_module
    import re

    match = re.search(r"<title[^>]*>(.*?)</title>", html, re.I | re.S)
    if not match:
        return ""
    return html_module.unescape(match.group(1)).strip()


def fetch(url: str, user_agent: str, timeout: float) -> tuple[int, str, str]:
    """Возвращает (status, html, error). Сетевые ошибки не бросают исключений."""
    request = urllib.request.Request(
        url, headers={"User-Agent": user_agent, "Accept-Language": "ru,en;q=0.5"}
    )
    try:
        with urllib.request.urlopen(request, timeout=timeout) as response:
            charset = response.headers.get_content_charset() or "utf-8"
            body = response.read()
            return response.status, body.decode(charset, "replace"), ""
    except urllib.error.HTTPError as error:
        return error.code, "", f"HTTP {error.code}"
    except (urllib.error.URLError, TimeoutError, OSError) as error:
        return 0, "", f"{type(error).__name__}: {error}"


class Crawler:
    def __init__(self, config: dict):
        self.config = config
        self.logic = config.get("logic", {})
        self.user_agent = self.logic.get("user_agent", DEFAULT_USER_AGENT)
        self.timeout = float(self.logic.get("timeout", 15))
        self.workers = int(self.logic.get("workers", 1))
        self.max_attempts = int(self.logic.get("max_attempts", 3))
        self.retry_delay = float(self.logic.get("retry_delay", 5))
        self.batch = int(self.logic.get("batch", 20))
        self.recrawl_interval = float(self.logic.get("recrawl_interval", 0))
        self.recrawl_limit = int(self.logic.get("recrawl_limit", 100))
        self.honor_robots = bool(self.logic.get("respect_robots", True))
        self.stale_after = float(self.logic.get("stale_after", 600))

        self.sources = [self._parse_source(entry) for entry in config.get("sources", [])]
        if not self.sources:
            raise ValueError("в конфиге нет ни одного источника")
        self.store = Store(config.get("db", {}))
        self.robots = RobotsCache(self.user_agent, self.timeout)
        self.stop_event = threading.Event()
        self.counters = {"fetched": 0, "changed": 0, "unchanged": 0, "failed": 0, "enqueued": 0}
        self.counters_lock = threading.Lock()
        self._pace_guard = threading.Lock()
        self._pace_locks: dict[str, threading.Lock] = {}
        self._last_request: dict[str, float] = {}

    def _parse_source(self, entry: dict) -> SourceSpec:
        name = entry["name"]
        if entry.get("crawl_delay") is None:
            delay = float(self.logic.get("delay", 1.0))
        else:
            delay = float(entry["crawl_delay"])
        return SourceSpec(
            name=name,
            start_urls=list(entry.get("start_urls", [])),
            sitemap_urls=list(entry.get("sitemap_urls", [])),
            delay=delay,
            rules=UrlRules(entry),
        )


    def _read_sitemap(self, url: str) -> list[str]:
        """Читает sitemap (в том числе индекс sitemap'ов) и отдаёт URL страниц."""
        status, body, error = fetch(url, self.user_agent, self.timeout)
        if status != 200 or not body:
            print(f"[sitemap] {url}: {error or status}", flush=True)
            return []
        import re

        locations = re.findall(r"<loc>\s*(.*?)\s*</loc>", body, re.I | re.S)
        urls: list[str] = []
        for location in locations:
            location = location.strip()
            if location.endswith(".xml") or ".xml?" in location:
                urls.extend(self._read_sitemap(location))
            else:
                urls.append(location)
        return urls

    def seed(self) -> None:
        for source in self.sources:
            normalized: list[str] = []
            for url in source.start_urls:
                candidate = normalize(url)
                if candidate and source.rules.allows(candidate, 0):
                    normalized.append(candidate)
            for sitemap in source.sitemap_urls:
                for url in self._read_sitemap(sitemap):
                    candidate = normalize(url)
                    if candidate and source.rules.allows(candidate, 0):
                        normalized.append(candidate)
            added = self.store.enqueue(normalized, source.name, 0)
            with self.counters_lock:
                self.counters["enqueued"] += added
            print(f"[seed] {source.name}: в очередь добавлено {added}", flush=True)


    def _pace(self, source: SourceSpec) -> bool:
        """Ждёт crawl_delay источника. True — за время ожидания пришёл stop."""
        with self._pace_guard:
            lock = self._pace_locks.get(source.name)
            if lock is None:
                lock = threading.Lock()
                self._pace_locks[source.name] = lock
        with lock:
            last = self._last_request.get(source.name, 0.0)
            gap = source.delay + random.uniform(0, source.delay * 0.2)
            remaining = gap - (time.monotonic() - last)
            if remaining > 0 and self.stop_event.wait(remaining):
                return True
            self._last_request[source.name] = time.monotonic()
        return self.stop_event.is_set()

    def process(self, source: SourceSpec, item: dict) -> None:
        if self._pace(source):
            return
        url = item["url"]
        depth = int(item.get("depth", 0))
        if self.honor_robots and not self.robots.allowed(url):
            self.store.finish(url)
            print(f"[robots] запрещено: {url}", flush=True)
            return
        status, html, error = fetch(url, self.user_agent, self.timeout)
        if status == 0 or status >= 400:
            self.store.fail(url, error or f"status {status}", self.max_attempts, self.retry_delay)
            with self.counters_lock:
                self.counters["failed"] += 1
            return

        digest = content_hash(html)
        previous = self.store.get_hash(url)
        if previous == digest:
            with self.counters_lock:
                self.counters["unchanged"] += 1
            self.store.finish(url)
            return

        self.store.save_document(url, html, source.name, digest)
        with self.counters_lock:
            self.counters["fetched"] += 1
            if previous is not None:
                self.counters["changed"] += 1

        links: list[str] = []
        for link in extract_links(html, url):
            candidate = normalize(link)
            if candidate and source.rules.allows(candidate, depth + 1):
                links.append(candidate)
        if links:
            added = self.store.enqueue(links, source.name, depth + 1)
            with self.counters_lock:
                self.counters["enqueued"] += added
        self.store.finish(url)


    def _worker(self, source: SourceSpec, work_queue: "thread_queue.Queue[dict | None]") -> None:
        while not self.stop_event.is_set():
            try:
                item = work_queue.get(timeout=1.0)
            except thread_queue.Empty:
                continue
            if item is None:
                work_queue.task_done()
                return
            try:
                self.process(source, item)
            except Exception as error:
                self.store.fail(item["url"], repr(error), self.max_attempts, self.retry_delay)
                with self.counters_lock:
                    self.counters["failed"] += 1
            finally:
                work_queue.task_done()

    def _crawl_source(self, source: SourceSpec) -> None:
        work_queue: "thread_queue.Queue[dict | None]" = thread_queue.Queue()
        threads = [
            threading.Thread(target=self._worker, args=(source, work_queue), daemon=True)
            for _ in range(self.workers)
        ]
        for thread in threads:
            thread.start()
        try:
            while not self.stop_event.is_set():
                items = self.store.claim(source.name, self.batch)
                if not items:
                    print(f"[{source.name}] очередь пуста, жду", flush=True)
                    if self.stop_event.wait(3.0):
                        break
                    if not self._has_pending(source.name):
                        break
                    continue
                for item in items:
                    work_queue.put(item)
                work_queue.join()
        finally:
            for _ in threads:
                work_queue.put(None)
            for thread in threads:
                thread.join(timeout=2.0)

    def _has_pending(self, source_name: str) -> bool:
        document = self.store.frontier.find_one({"source": source_name, "status": "pending"})
        return document is not None


    def run(self, once: bool = False) -> None:
        if not self.store.ping():
            raise SystemExit("MongoDB недоступна: проверьте секцию db в конфиге")
        self.seed()
        resumed = self.store.release_in_progress()
        if resumed:
            print(f"[resume] возвращено в очередь после падения: {resumed}", flush=True)
        started = time.time()
        while not self.stop_event.is_set():
            for source in self.sources:
                if self.stop_event.is_set():
                    break
                print(f"[{source.name}] задержка {source.delay:.1f}s, воркеров {self.workers}",
                      flush=True)
                self._crawl_source(source)
            if self.recrawl_interval > 0:
                recrawl_queued = 0
                for source in self.sources:
                    due = self.store.due_for_recrawl(source.name, self.recrawl_interval,
                                                     self.recrawl_limit)
                    if due:
                        recrawl_queued += len(due)
                        print(f"[recrawl] {source.name}: {len(due)} документов", flush=True)
                if once and recrawl_queued:
                    for source in self.sources:
                        self._crawl_source(source)
            if once:
                break
            if not any(self._has_pending(source.name) for source in self.sources):
                print("[done] очередь пуста", flush=True)
                break
        elapsed = time.time() - started
        stats = self.store.stats()
        print(
            f"[итог] секунд={elapsed:.0f} скачано={self.counters['fetched']} "
            f"изменилось={self.counters['changed']} без_изменений={self.counters['unchanged']} "
            f"ошибок={self.counters['failed']} добавлено_в_очередь={self.counters['enqueued']}",
            flush=True,
        )
        print(f"[база] {stats}", flush=True)

    def request_stop(self, *_args) -> None:
        print("[stop] получен сигнал, завершаю текущие запросы", flush=True)
        self.stop_event.set()


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Поисковый робот (лаба 02)")
    parser.add_argument("config", help="путь до YAML-конфига")
    parser.add_argument("--once", action="store_true", help="один проход по очереди и выход")
    parser.add_argument("--stats", action="store_true", help="только показать состояние базы")
    args = parser.parse_args(argv)

    config_path = Path(args.config)
    if not config_path.exists():
        print(f"конфиг не найден: {config_path}", file=sys.stderr)
        return 2
    with config_path.open("r", encoding="utf-8") as handle:
        config = yaml.safe_load(handle)

    if args.stats:
        store = Store(config.get("db", {}))
        print(store.stats())
        store.close()
        return 0

    crawler = Crawler(config)
    signal.signal(signal.SIGINT, crawler.request_stop)
    signal.signal(signal.SIGTERM, crawler.request_stop)
    try:
        crawler.run(once=args.once)
    finally:
        crawler.store.close()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
