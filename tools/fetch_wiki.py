#!/usr/bin/env python3
"""Выкачка статей Википедии в JSONL-корпус (лаба 01 + подготовка 02).

Два режима:

  python3 tools/fetch_wiki.py crawl --root "Категория:Астрономия" \\
      --out corpus/astro --max-articles 100000

      Обходит дерево категорий, выкачивает викитекст каждой статьи и пишет:
        corpus/astro/documents.jsonl   — по документу на строку
        corpus/astro/categories.jsonl  — принадлежность страниц категориям
        corpus/astro/progress.json     — состояние обхода (продолжение после остановки)

  python3 tools/fetch_wiki.py from_list --titles titles.txt --out corpus/astro

Выход: UTF-8 без BOM, поля id, url, title, wikitext, text, source, ts.
"""
from __future__ import annotations

import argparse
import gzip
import json
import os
import re
import sys
import time
import urllib.error
import urllib.parse
import urllib.request
from concurrent.futures import ThreadPoolExecutor, as_completed
from typing import Iterable

API = "https://ru.wikipedia.org/w/api.php"
USER_AGENT = (
    "IRLabStudent/1.0 (MAI information-retrieval course lab; "
    "contact: student@example.invalid) python-urllib"
)


class ApiError(RuntimeError):
    pass


class Api:
    """Обёртка над API с повторами и троттлингом.

    Википедия отдаёт 429 при частых запросах, поэтому задержка адаптивная:
    после каждой ошибки она растёт, после успешных запросов плавно снижается.
    """

    def __init__(self, delay: float = 0.15, max_delay: float = 30.0) -> None:
        self.delay = delay
        self.base_delay = delay
        self.max_delay = max_delay
        self.requests = 0

    def query(self, params: dict) -> dict:
        payload = dict(params)
        payload.setdefault("format", "json")
        payload.setdefault("formatversion", "2")
        url = API + "?" + urllib.parse.urlencode(payload)

        for attempt in range(8):
            time.sleep(self.delay)
            request = urllib.request.Request(
                url, headers={"User-Agent": USER_AGENT, "Accept-Encoding": "gzip"}
            )
            try:
                with urllib.request.urlopen(request, timeout=45) as response:
                    raw = response.read()
                    if response.headers.get("Content-Encoding") == "gzip":
                        raw = gzip.decompress(raw)
                self.requests += 1
                self.delay = max(self.base_delay, self.delay * 0.85)
                return json.loads(raw)
            except urllib.error.HTTPError as error:
                if error.code in (429, 500, 502, 503, 504):
                    self.delay = min(self.max_delay, self.delay * 2 + 0.5)
                    time.sleep(self.delay * (attempt + 1))
                    continue
                raise ApiError(f"HTTP {error.code} for {url}") from error
            except (urllib.error.URLError, TimeoutError, json.JSONDecodeError) as error:
                self.delay = min(self.max_delay, self.delay * 1.5 + 0.2)
                time.sleep(self.delay)
                if attempt == 7:
                    raise ApiError(f"network failure: {error}") from error
        raise ApiError(f"giving up on {url}")


def iter_category_members(api: Api, category: str) -> tuple[list[int], list[str]]:
    """Возвращает (id статей, названия подкатегорий) для одной категории."""
    articles: list[int] = []
    subcats: list[str] = []
    cont: dict = {}
    while True:
        params = {
            "action": "query",
            "generator": "categorymembers",
            "gcmtitle": category,
            "gcmlimit": "500",
            "gcmprop": "ids|title",
        }
        params.update(cont)
        data = api.query(params)
        for member in data.get("query", {}).get("pages", []):
            title = member["title"]
            if title.startswith("Категория:"):
                subcats.append(title)
            elif member.get("ns") == 0:
                articles.append(member["pageid"])
        if "continue" in data:
            cont = data["continue"]
        else:
            return articles, subcats


def fetch_pages(api: Api, page_ids: Iterable[int]) -> list[dict]:
    """Забирает викитекст пачками по 50 страниц (предел для prop=revisions)."""
    ids = list(page_ids)
    results: list[dict] = []
    for start in range(0, len(ids), 50):
        batch = ids[start : start + 50]
        params = {
            "action": "query",
            "pageids": "|".join(str(x) for x in batch),
            "prop": "revisions|info",
            "rvprop": "content|timestamp",
            "rvslots": "main",
            "inprop": "url",
            "redirects": "1",
        }
        data = api.query(params)
        for page in data.get("query", {}).get("pages", []):
            revisions = page.get("revisions") or []
            if not revisions:
                continue
            slots = revisions[0].get("slots", {})
            main = slots.get("main", {})
            content = main.get("content")
            if content is None:
                content = revisions[0].get("*", "")
            results.append(
                {
                    "id": page["pageid"],
                    "title": page["title"],
                    "url": page.get("fullurl") or canonical_url(page["title"]),
                    "wikitext": content,
                    "ts": revisions[0].get("timestamp", ""),
                }
            )
    return results


def canonical_url(title: str) -> str:
    slug = title.replace(" ", "_")
    return "https://ru.wikipedia.org/wiki/" + urllib.parse.quote(slug)


WIKI_LINK = re.compile(r"\[\[([^\]|#]+)(?:#[^\]|]*)?(?:\|([^\]]*))?\]\]")
TEMPLATE = re.compile(r"\{\{[^{}]*\}\}")
REF = re.compile(r"<ref[^>]*>.*?</ref>", re.DOTALL | re.IGNORECASE)
REF_SELF = re.compile(r"<ref[^>]*/>", re.IGNORECASE)
TAG = re.compile(r"<[^>]+>")
HEADING = re.compile(r"^=+\s*(.*?)\s*=+\s*$", re.MULTILINE)
EXTERNAL = re.compile(r"\[https?://[^\]]*\]")
QUOTE_MARKUP = re.compile(r"'{2,}")


def wikitext_to_plain(text: str) -> str:
    """Грубое извлечение текста из викитекста.

    Это не парсер MediaWiki: цель — чистый текст для индексации, а не точное
    воспроизведение разметки. Все потери фиксируются в отчёте лабы 01.
    """
    text = REF.sub(" ", text)
    text = REF_SELF.sub(" ", text)
    for _ in range(6):
        new_text = TEMPLATE.sub(" ", text)
        if new_text == text:
            break
        text = new_text
    text = WIKI_LINK.sub(lambda m: m.group(2) or m.group(1), text)
    text = EXTERNAL.sub(" ", text)
    text = HEADING.sub(lambda m: "\n" + m.group(1) + "\n", text)
    text = QUOTE_MARKUP.sub("", text)
    text = TAG.sub(" ", text)
    text = text.replace("&nbsp;", " ").replace("&mdash;", "—").replace("&quot;", '"')
    text = text.replace("&amp;", "&").replace("&lt;", "<").replace("&gt;", ">")
    lines = []
    for line in text.splitlines():
        stripped = line.strip()
        if not stripped:
            continue
        if stripped[0] in "*#:;|!{}[]" and len(stripped) < 3:
            continue
        lines.append(stripped.lstrip("*#:;| "))
    return "\n".join(lines)


def load_progress(path: str) -> dict:
    if not os.path.exists(path):
        return {"visited": [], "queue": [], "documents": 0}
    try:
        with open(path, encoding="utf-8") as handle:
            state = json.load(handle)
    except (OSError, json.JSONDecodeError):
        return {"visited": [], "queue": [], "documents": 0}
    if "documents" not in state:
        state["documents"] = state.get("done_ids", 0) or 0
    state["documents"] = int(state["documents"])
    state["visited"] = list(state.get("visited") or [])
    state["queue"] = list(state.get("queue") or [])
    return state


def save_progress(path: str, visited: list[str], queue: list[str], documents: int) -> None:
    tmp = path + ".tmp"
    with open(tmp, "w", encoding="utf-8") as handle:
        json.dump({"visited": visited, "queue": queue, "documents": documents}, handle)
    os.replace(tmp, path)


def collect_page_ids(api: Api, root: str, depth_limit: int = 0,
                     workers: int = 16) -> tuple[list[int], dict[int, str]]:
    """Собирает id статей в дереве категорий параллельно по уровням.

    Обход «волнами»: все категории одного уровня опрашиваются одновременно,
    затем берётся следующий уровень. Это в разы быстрее последовательного
    обхода при том же числе запросов.
    """
    seen = {root}
    frontier = [root]
    article_ids: list[int] = []
    article_category: dict[int, str] = {}
    cats_done = 0
    started = time.time()

    def probe(category: str) -> tuple[str, list[int], list[str]]:
        local = Api(delay=0.0)
        try:
            ids, subs = iter_category_members(local, category)
            return category, ids, subs
        except ApiError as error:
            print(f"[warn] {category}: {error}", file=sys.stderr)
            return category, [], []

    level = 0
    while frontier:
        level += 1
        next_frontier: list[str] = []
        with ThreadPoolExecutor(max_workers=workers) as pool:
            for category, ids, subs in pool.map(probe, frontier):
                cats_done += 1
                for page_id in ids:
                    article_ids.append(page_id)
                    article_category[page_id] = category
                if depth_limit == 0 or level < depth_limit:
                    for sub in subs:
                        if sub not in seen:
                            seen.add(sub)
                            next_frontier.append(sub)
        frontier = next_frontier
        print(
            f"[crawl {time.time()-started:6.0f}s] level={level} cats={cats_done} "
            f"queue={len(frontier)} articles={len(article_ids)}",
            flush=True,
        )

    ordered = list(dict.fromkeys(article_ids))
    print(f"[crawl done {time.time()-started:.0f}s] categories={len(seen)} articles={len(ordered)}",
          flush=True)
    return ordered, article_category


def fetch_batch(api: Api, page_ids: list[int]) -> list[dict]:
    return fetch_pages(api, page_ids)


def crawl_parallel(args: argparse.Namespace) -> int:
    """Параллельная выкачка: последовательный сбор id, затем пул потоков на контент."""
    os.makedirs(args.out, exist_ok=True)
    api = Api(delay=args.delay)
    ids, id_category = collect_page_ids(api, args.root, workers=args.threads * 2)
    if args.max_articles:
        ids = ids[: args.max_articles]

    docs_path = os.path.join(args.out, "documents.jsonl")
    cats_path = os.path.join(args.out, "categories.jsonl")
    shard_dir = os.path.join(args.out, "shards")
    os.makedirs(shard_dir, exist_ok=True)

    with open(cats_path, "w", encoding="utf-8") as handle:
        for page_id in ids:
            handle.write(json.dumps({"page": page_id, "category": id_category[page_id]},
                                    ensure_ascii=False) + "\n")

    batches = [ids[i : i + 50] for i in range(0, len(ids), 50)]
    threads = max(1, args.threads)
    print(f"batches={len(batches)} threads={threads} docs_target={len(ids)}", flush=True)

    fetched = 0
    started = time.time()
    shard_paths: list[str] = []

    def work(index_and_batch: tuple[int, list[int]]) -> tuple[int, int]:
        index, batch = index_and_batch
        shard = os.path.join(shard_dir, f"part-{index:05d}.jsonl")
        with open(shard, "w", encoding="utf-8") as handle:
            pages = fetch_batch(Api(delay=args.delay), batch)
            written = 0
            for page in pages:
                text = wikitext_to_plain(page["wikitext"])
                if len(text) < args.min_chars:
                    continue
                handle.write(
                    json.dumps(
                        {
                            "id": page["id"],
                            "url": page["url"],
                            "title": page["title"],
                            "text": text,
                            "wikitext_len": len(page["wikitext"]),
                            "text_len": len(text),
                            "source": "ru.wikipedia.org",
                            "category": id_category.get(page["id"], ""),
                            "ts": page["ts"],
                        },
                        ensure_ascii=False,
                    )
                    + "\n"
                )
                written += 1
        return index, written

    with ThreadPoolExecutor(max_workers=threads) as pool:
        futures = {pool.submit(work, (i, b)): i for i, b in enumerate(batches)}
        for future in as_completed(futures):
            try:
                index, written = future.result()
            except Exception as error:
                print(f"[warn] batch failed: {error}", file=sys.stderr)
                continue
            shard_paths.append(os.path.join(shard_dir, f"part-{index:05d}.jsonl"))
            fetched += written
            elapsed = time.time() - started
            rate = fetched / elapsed * 60 if elapsed > 0 else 0
            print(f"[{elapsed:6.0f}s] docs={fetched}/{len(ids)} rate={rate:.0f}/min", flush=True)

    shard_paths.sort()
    with open(docs_path, "w", encoding="utf-8") as out:
        for shard in shard_paths:
            if os.path.exists(shard):
                with open(shard, encoding="utf-8") as handle:
                    for line in handle:
                        out.write(line)
    print(f"готово: {fetched} документов за {time.time()-started:.0f}s, файл {docs_path}")
    return 0


def crawl(args: argparse.Namespace) -> int:
    os.makedirs(args.out, exist_ok=True)
    api = Api(delay=args.delay)
    progress_path = os.path.join(args.out, "progress.json")
    docs_path = os.path.join(args.out, "documents.jsonl")
    cats_path = os.path.join(args.out, "categories.jsonl")

    state = load_progress(progress_path)
    visited = set(state.get("visited", []))
    queue = list(state.get("queue", [])) or [args.root]
    done = int(state.get("documents", 0))

    fetched = 0
    started = time.time()
    docs_handle = open(docs_path, "a", encoding="utf-8")
    cats_handle = open(cats_path, "a", encoding="utf-8")
    try:
        while queue and fetched < args.max_articles:
            category = queue.pop()
            if category in visited:
                continue
            visited.add(category)
            try:
                page_ids, subcats = iter_category_members(api, category)
            except ApiError as error:
                print(f"[warn] category failed: {category}: {error}", file=sys.stderr)
                continue
            for sub in subcats:
                if sub not in visited:
                    queue.append(sub)
            for page_id in page_ids:
                cats_handle.write(json.dumps({"page": page_id, "category": category},
                                             ensure_ascii=False) + "\n")
            if not page_ids:
                continue

            try:
                pages = fetch_pages(api, page_ids)
            except ApiError as error:
                print(f"[warn] pages failed for {category}: {error}", file=sys.stderr)
                continue

            for page in pages:
                text = wikitext_to_plain(page["wikitext"])
                if len(text) < args.min_chars:
                    continue
                record = {
                    "id": page["id"],
                    "url": page["url"],
                    "title": page["title"],
                    "text": text,
                    "wikitext_len": len(page["wikitext"]),
                    "text_len": len(text),
                    "source": "ru.wikipedia.org",
                    "category": category,
                    "ts": page["ts"],
                }
                docs_handle.write(json.dumps(record, ensure_ascii=False) + "\n")
                fetched += 1
            docs_handle.flush()
            cats_handle.flush()
            save_progress(progress_path, sorted(visited), queue, done + fetched)

            elapsed = time.time() - started
            rate = fetched / elapsed * 60 if elapsed > 0 else 0
            print(
                f"[{elapsed:7.0f}s] cats={len(visited)} queue={len(queue)} "
                f"docs={fetched} rate={rate:.0f}/min",
                flush=True,
            )
            if fetched % 500 < 50:
                print(f"          обход: {os.path.abspath(args.out)}", flush=True)
    finally:
        docs_handle.close()
        cats_handle.close()
        save_progress(progress_path, sorted(visited), queue, done + fetched)

    print(f"готово: документов {fetched}, категорий {len(visited)}, за {time.time()-started:.0f}s")
    return 0


def from_list(args: argparse.Namespace) -> int:
    """Забирает статьи по списку названий (например, собранному по дампу)."""
    os.makedirs(args.out, exist_ok=True)
    api = Api(delay=args.delay)
    titles = [line.strip() for line in open(args.titles, encoding="utf-8") if line.strip()]
    docs_path = os.path.join(args.out, "documents.jsonl")
    fetched = 0
    with open(docs_path, "a", encoding="utf-8") as handle:
        for start in range(0, len(titles), 50):
            batch = titles[start : start + 50]
            params = {
                "action": "query",
                "titles": "|".join(batch),
                "prop": "revisions|info",
                "rvprop": "content|timestamp",
                "rvslots": "main",
                "inprop": "url",
            }
            data = api.query(params)
            for page in data.get("query", {}).get("pages", []):
                revisions = page.get("revisions") or []
                if not revisions or page.get("missing"):
                    continue
                content = revisions[0].get("slots", {}).get("main", {}).get("content", "")
                text = wikitext_to_plain(content)
                if len(text) < args.min_chars:
                    continue
                handle.write(
                    json.dumps(
                        {
                            "id": page["pageid"],
                            "url": page.get("fullurl") or canonical_url(page["title"]),
                            "title": page["title"],
                            "text": text,
                            "wikitext_len": len(content),
                            "text_len": len(text),
                            "source": "ru.wikipedia.org",
                            "category": args.root,
                            "ts": revisions[0].get("timestamp", ""),
                        },
                        ensure_ascii=False,
                    )
                    + "\n"
                )
                fetched += 1
            handle.flush()
            print(f"docs={fetched} title_batch={start//50}", flush=True)
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("mode", choices=["crawl", "from_list"])
    parser.add_argument("--root", default="Категория:Астрономия")
    parser.add_argument("--out", default="corpus/wiki")
    parser.add_argument("--titles")
    parser.add_argument("--max-articles", type=int, default=100_000)
    parser.add_argument("--min-chars", type=int, default=500,
                        help="минимальная длина чистого текста статьи")
    parser.add_argument("--threads", type=int, default=8,
                        help="число параллельных потоков для выкачки контента")
    parser.add_argument("--sequential", action="store_true",
                        help="последовательный режим (медленный, для отладки)")
    parser.add_argument("--delay", type=float, default=0.15,
                        help="базовая пауза между запросами к API, секунды")
    args = parser.parse_args()
    if args.mode != "crawl":
        return from_list(args)
    return crawl(args) if args.sequential else crawl_parallel(args)


if __name__ == "__main__":
    raise SystemExit(main())
