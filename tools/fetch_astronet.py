#!/usr/bin/env python3
"""Выкачка второго источника корпуса: статьи «Астронета» (astronet.ru).

Зачем второй источник: в задании лабы 01 требуется «источников в итоговом
индексе не менее двух», а тематических статей Википедии по астрономии
не хватает до 30 000 (после фильтра по теме остаётся ~22 000).

Что делает скрипт:
  * берёт sitemap.xml, из него — разделы /db/sect/<id>;
  * обходит страницы разделов с пагинацией ?page=N, собирает карточки
    статей /db/msg/<id>;
  * по каждой карточке скачивает страницу, вытаскивает заголовок и текст
    (сайт в windows-1251, поэтому декодируем явно);
  * пишет JSONL в том же формате, что и корпус Википедии:
    {"id", "url", "title", "text", "source"}.

Вежливость: задержка между запросами, один поток, User-Agent с контактом.
Прерывание безопасно: уже записанные строки остаются, повторный запуск
пропускает обработанные id (журнал в --state).

    python3 tools/fetch_astronet.py --out corpus/space/astronet.jsonl \
        --state corpus/space/astronet_state.json --target 12000 --delay 0.7
"""


import argparse
import gzip
import html
import json
import os
import queue
import re
import sys
import threading
import time
import urllib.error
import urllib.request

BASE = "https://www.astronet.ru"
USER_AGENT = ("IRLabStudent/1.0 (MAI information-retrieval course lab; "
              "contact: student@example.invalid)")

RE_LOC = re.compile(r"<loc>(.*?)</loc>")
RE_MSG = re.compile(r"/db/msg/(\d+)")
RE_SECT_ID = re.compile(r"/db/sect/(\d+)")
RE_TITLE = re.compile(r"<title>Астронет\s*&gt;\s*(.*?)</title>", re.S)
RE_PARAGRAPH = re.compile(r"(?s)<p[^>]*>(.*?)</p>")
RE_TAG = re.compile(r"<[^>]+>")


def fetch(url: str, timeout: float, attempts: int = 3) -> str | None:
    """Скачивает страницу и декодирует её из windows-1251."""
    for attempt in range(attempts):
        try:
            request = urllib.request.Request(
                url, headers={"User-Agent": USER_AGENT, "Accept-Encoding": "gzip"})
            with urllib.request.urlopen(request, timeout=timeout) as response:
                raw = response.read()
                if response.headers.get("Content-Encoding") == "gzip":
                    raw = gzip.decompress(raw)
            return raw.decode("cp1251", "replace")
        except (urllib.error.URLError, TimeoutError, OSError):
            time.sleep(1.5 * (attempt + 1))
    return None


def clean(fragment: str) -> str:
    text = RE_TAG.sub(" ", fragment)
    text = html.unescape(text).replace("\xa0", " ")
    return re.sub(r"\s+", " ", text).strip()


def article_text(page: str) -> tuple[str, str]:
    """Возвращает (заголовок, текст). Текст — только абзацы <p>."""
    title_match = RE_TITLE.search(page)
    title = clean(title_match.group(1)) if title_match else ""
    body = re.sub(r"(?s)<script.*?</script>", " ", page)
    body = re.sub(r"(?s)<style.*?</style>", " ", body)
    paragraphs = [clean(p) for p in RE_PARAGRAPH.findall(body)]
    useful = [p for p in paragraphs if len(p) >= 80]
    return title, "\n".join(useful)


def section_urls(sitemap: str) -> list[str]:
    """Разделы статей и их архивы: только /db/sect/, словари не нужны."""
    urls = []
    for loc in RE_LOC.findall(sitemap):
        if "/db/sect/" not in loc:
            continue
        urls.append(loc.replace("http://", "https://", 1))
    return urls


def collect_ids(sections: list[str], delay: float, timeout: float,
                wanted: int, workers: int) -> list[int]:
    """Собирает id статей, обходя разделы и их архивы.

    Пагинации вида ?page=N на «Астронете» нет: раздел режется по годам и
    месяцам через ?d=YYYY и ?d=YYYY-MM. Часть таких ссылок есть в sitemap,
    остальные находятся только на самих страницах, поэтому очередь растёт
    по ходу обхода (как у краулера), а не задаётся заранее.
    """
    seen: dict[int, None] = {}
    visited: set[str] = set()
    lock = threading.Lock()
    stop = threading.Event()
    todo: queue.Queue[str] = queue.Queue()

    def push(url: str) -> None:
        with lock:
            if url not in visited:
                visited.add(url)
                todo.put(url)

    for section in sections:
        push(section)

    def worker() -> None:
        while not stop.is_set():
            try:
                url = todo.get_nowait()
            except queue.Empty:
                if threading.active_count() <= workers + 1:
                    return
                time.sleep(0.2)
                continue
            try:
                page = fetch(url, timeout)
                time.sleep(delay)
                if page is None:
                    continue
                ids = [int(x) for x in RE_MSG.findall(page)]
                section_id = RE_SECT_ID.search(url)
                if section_id:
                    base = f"/db/sect/{section_id.group(1)}?d="
                    for suffix in set(re.findall(re.escape(base) + r"([\w-]+)",
                                                 page)):
                        push(f"{BASE}{base}{suffix}")
                with lock:
                    for article_id in ids:
                        seen.setdefault(article_id, None)
                    total = len(seen)
                    if ids:
                        print(f"{url} +{len(ids)}, всего id {total}", flush=True)
                if total >= wanted:
                    stop.set()
            finally:
                todo.task_done()

    threads = [threading.Thread(target=worker, daemon=True)
               for _ in range(max(1, workers))]
    for thread in threads:
        thread.start()
    for thread in threads:
        thread.join()
    return list(seen)


def load_state(path: str) -> dict:
    if os.path.exists(path):
        try:
            with open(path, encoding="utf-8") as handle:
                state = json.load(handle)
            state["done"] = set(state.get("done", []))
            return state
        except (OSError, json.JSONDecodeError):
            pass
    return {"done": set(), "written": 0}


def save_state(path: str, state: dict) -> None:
    tmp = path + ".tmp"
    with open(tmp, "w", encoding="utf-8") as handle:
        json.dump({"done": sorted(state["done"]), "written": state["written"]}, handle)
    os.replace(tmp, path)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--out", required=True)
    parser.add_argument("--state", required=True)
    parser.add_argument("--target", type=int, default=12000)
    parser.add_argument("--delay", type=float, default=0.7,
                        help="пауза между запросами внутри воркера, секунды")
    parser.add_argument("--workers", type=int, default=4,
                        help="параллельных загрузчиков (вежливость к сайту)")
    parser.add_argument("--timeout", type=float, default=25.0)
    parser.add_argument("--min-chars", type=int, default=800)
    parser.add_argument("--id-offset", type=int, default=100_000_000)
    parser.add_argument("--ids-cache", default="",
                        help="файл с собранными id статей (переживает перезапуск)")
    args = parser.parse_args()

    sitemap = fetch(BASE + "/sitemap.xml", args.timeout)
    if sitemap is None:
        print("не удалось прочитать sitemap", file=sys.stderr)
        return 1
    sections = section_urls(sitemap)
    print(f"разделов в sitemap: {len(sections)}", flush=True)

    state = load_state(args.state)
    candidates: list[int] = []
    if args.ids_cache and os.path.exists(args.ids_cache):
        with open(args.ids_cache, encoding="utf-8") as handle:
            candidates = [int(x) for x in handle.read().split()]
        print(f"id из кеша: {len(candidates)}", flush=True)
    if len(candidates) < args.target + 2000:
        candidates = collect_ids(sections, args.delay, args.timeout,
                                 args.target + len(state["done"]) + 1000,
                                 args.workers)
        if args.ids_cache:
            with open(args.ids_cache, "w", encoding="utf-8") as handle:
                handle.write("\n".join(str(i) for i in candidates))
    todo = [i for i in candidates if i not in state["done"]]
    print(f"к скачиванию: {len(todo)} статей, воркеров {args.workers}", flush=True)

    mode = "a" if os.path.exists(args.out) else "w"
    lock = threading.Lock()
    work: queue.Queue[int] = queue.Queue()
    for article_id in todo:
        work.put(article_id)

    written = 0
    stop = threading.Event()

    def worker() -> None:
        nonlocal written
        while not stop.is_set():
            try:
                article_id = work.get_nowait()
            except queue.Empty:
                return
            try:
                if state["written"] + written >= args.target:
                    stop.set()
                    return
                if article_id in state["done"]:
                    continue
                page = fetch(f"{BASE}/db/msg/{article_id}", args.timeout)
                time.sleep(args.delay)
                with lock:
                    state["done"].add(article_id)
                if page is None:
                    continue
                title, text = article_text(page)
                if len(text) < args.min_chars:
                    continue
                record = {
                    "id": args.id_offset + article_id,
                    "url": f"{BASE}/db/msg/{article_id}",
                    "title": title,
                    "text": text,
                    "source": "astronet.ru",
                }
                line = json.dumps(record, ensure_ascii=False) + "\n"
                with lock:
                    out.write(line)
                    out.flush()
                    written += 1
                    if written % 200 == 0:
                        print(f"  записано {written}, всего "
                              f"{state['written'] + written}", flush=True)
                        save_state(args.state, {"done": state["done"],
                                                "written": state["written"] + written})
            finally:
                work.task_done()

    threads = [threading.Thread(target=worker, daemon=True)
               for _ in range(max(1, args.workers))]
    out = open(args.out, mode, encoding="utf-8")
    try:
        for thread in threads:
            thread.start()
        for thread in threads:
            thread.join()
    except KeyboardInterrupt:
        stop.set()
        print("\nпрервано, прогресс сохранён", flush=True)
    finally:
        out.close()
        state["written"] += written
        save_state(args.state, state)

    print(f"готово: добавлено {written}, всего в файле {state['written']}", flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
