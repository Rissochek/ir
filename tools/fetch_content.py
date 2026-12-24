#!/usr/bin/env python3
"""Выкачка викитекста по готовому списку id страниц в JSONL-корпус.

Список id готовит tools/collect_ids.py. Здесь только тяжёлая часть: контент
пачками по 50 страниц в несколько потоков, с докачкой после обрыва.

  python3 tools/fetch_content.py --ids ids.json --out corpus/space \\
      --threads 6 --min-chars 1500

Результат:
  corpus/space/documents.jsonl  — по документу на строку (JSONL, UTF-8)
  corpus/space/shards/*.jsonl   — промежуточные шарды: обрыв не теряет работу
  corpus/space/fetch_state.json — какие страницы уже обработаны
"""
from __future__ import annotations

import argparse
import gzip
import json
import os
import random
import re
import sys
import time
import urllib.error
import urllib.parse
import urllib.request
from concurrent.futures import ThreadPoolExecutor, as_completed

API = "https://ru.wikipedia.org/w/api.php"
USER_AGENT = (
    "IRLabStudent/1.0 (MAI information-retrieval course lab; "
    "contact: student@example.invalid) python-urllib"
)

RE_REF = re.compile(r"<ref[^>]*>.*?</ref>", re.DOTALL | re.IGNORECASE)
RE_REF_SELF = re.compile(r"<ref[^>]*/>", re.IGNORECASE)
RE_TEMPLATE = re.compile(r"\{\{[^{}]*\}\}")
RE_TABLE = re.compile(r"\{\|.*?\|\}", re.DOTALL)
RE_LINK = re.compile(r"\[\[([^\]|#]+)(?:#[^\]|]*)?(?:\|([^\]]*))?\]\]")
RE_EXTERNAL = re.compile(r"\[https?://[^\]]*\]")
RE_HEADING = re.compile(r"^=+\s*(.*?)\s*=+\s*$", re.MULTILINE)
RE_TAG = re.compile(r"<[^>]+>")
RE_QUOTES = re.compile(r"'{2,}")
RE_COMMENT = re.compile(r"<!--.*?-->", re.DOTALL)
RE_MULTISPACE = re.compile(r"[ \t]{2,}")

HTML_ENTITIES = {
    "&nbsp;": " ",
    "&mdash;": "—",
    "&ndash;": "–",
    "&quot;": '"',
    "&amp;": "&",
    "&lt;": "<",
    "&gt;": ">",
    "&laquo;": "«",
    "&raquo;": "»",
    "&#160;": " ",
}


def wikitext_to_plain(text: str) -> str:
    """Грубое извлечение текста: цель — чистый поток слов для индексации.

    Это не парсер MediaWiki. Всё, что потеряно (шаблоны, таблицы, сноски),
    описывается в отчёте лабы 01; для поиска эти потери допустимы.
    """
    text = RE_COMMENT.sub(" ", text)
    text = RE_REF.sub(" ", text)
    text = RE_REF_SELF.sub(" ", text)
    text = RE_TABLE.sub(" ", text)
    for _ in range(8):
        stripped = RE_TEMPLATE.sub(" ", text)
        if stripped == text:
            break
        text = stripped
    text = RE_LINK.sub(lambda match: match.group(2) or match.group(1), text)
    text = RE_EXTERNAL.sub(" ", text)
    text = RE_HEADING.sub(lambda match: "\n" + match.group(1) + "\n", text)
    text = RE_QUOTES.sub("", text)
    text = RE_TAG.sub(" ", text)
    for entity, replacement in HTML_ENTITIES.items():
        text = text.replace(entity, replacement)

    lines = []
    for line in text.splitlines():
        stripped = line.strip()
        if not stripped:
            continue
        if len(stripped) < 3 and stripped[0] in "*#:;|!{}[]":
            continue
        lines.append(stripped.lstrip("*#:;| "))
    return RE_MULTISPACE.sub(" ", "\n".join(lines))


class ApiError(RuntimeError):
    pass


def api_request(params: dict, timeout: float, attempts: int = 6) -> dict:
    payload = dict(params)
    payload.setdefault("format", "json")
    payload.setdefault("formatversion", "2")
    url = API + "?" + urllib.parse.urlencode(payload)
    last_error: Exception | None = None
    for attempt in range(attempts):
        try:
            request = urllib.request.Request(
                url, headers={"User-Agent": USER_AGENT, "Accept-Encoding": "gzip"}
            )
            with urllib.request.urlopen(request, timeout=timeout) as response:
                raw = response.read()
                if response.headers.get("Content-Encoding") == "gzip":
                    raw = gzip.decompress(raw)
            return json.loads(raw)
        except urllib.error.HTTPError as error:
            last_error = error
            if error.code in (429, 500, 502, 503, 504):
                time.sleep(1.5 * (attempt + 1) + random.random())
                continue
            raise ApiError(f"HTTP {error.code}") from error
        except (urllib.error.URLError, TimeoutError, OSError, json.JSONDecodeError) as error:
            last_error = error
            time.sleep(1.0 * (attempt + 1) + random.random())
    raise ApiError(f"request failed after {attempts} attempts: {last_error}")


def fetch_batch(batch: list[int], timeout: float) -> list[dict]:
    data = api_request(
        {
            "action": "query",
            "pageids": "|".join(str(x) for x in batch),
            "prop": "revisions|info",
            "rvprop": "content|timestamp",
            "rvslots": "main",
            "inprop": "url",
            "redirects": "1",
        },
        timeout,
    )
    pages = []
    for page in data.get("query", {}).get("pages", []):
        revisions = page.get("revisions") or []
        if not revisions:
            continue
        content = revisions[0].get("slots", {}).get("main", {}).get("content") or ""
        pages.append(
            {
                "id": page["pageid"],
                "title": page["title"],
                "url": page.get("fullurl")
                or "https://ru.wikipedia.org/wiki/"
                + urllib.parse.quote(page["title"].replace(" ", "_")),
                "wikitext": content,
                "ts": revisions[0].get("timestamp", ""),
            }
        )
    return pages


def load_state(path: str) -> tuple[set[int], int]:
    if not os.path.exists(path):
        return set(), 0
    try:
        with open(path, encoding="utf-8") as handle:
            state = json.load(handle)
    except (OSError, json.JSONDecodeError):
        return set(), 0
    return set(state.get("done", [])), int(state.get("documents", 0))


def save_state(path: str, done: set[int], documents: int) -> None:
    tmp = path + ".tmp"
    with open(tmp, "w", encoding="utf-8") as handle:
        json.dump({"done": sorted(done), "documents": documents}, handle)
    os.replace(tmp, path)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--ids", required=True, help="JSON со списком id страниц")
    parser.add_argument("--out", required=True, help="каталог корпуса")
    parser.add_argument("--threads", type=int, default=6)
    parser.add_argument("--min-chars", type=int, default=1500,
                        help="минимальная длина чистого текста: короткие статьи не нужны")
    parser.add_argument("--timeout", type=float, default=25.0)
    parser.add_argument("--batch", type=int, default=50)
    parser.add_argument("--limit", type=int, default=0, help="0 — все страницы")
    args = parser.parse_args()

    os.makedirs(args.out, exist_ok=True)
    shard_dir = os.path.join(args.out, "shards")
    os.makedirs(shard_dir, exist_ok=True)
    state_path = os.path.join(args.out, "fetch_state.json")

    with open(args.ids, encoding="utf-8") as handle:
        raw = json.load(handle)
    pages: dict[str, str] = raw.get("pages", {}) if isinstance(raw, dict) else {}
    page_ids = sorted(int(x) for x in pages.keys())
    if args.limit:
        page_ids = page_ids[: args.limit]

    done, documents = load_state(state_path)
    remaining = [x for x in page_ids if x not in done]
    print(f"всего страниц {len(page_ids)}, уже скачано {len(done)}, осталось {len(remaining)}",
          flush=True)

    batches = [remaining[i : i + args.batch] for i in range(0, len(remaining), args.batch)]
    random.shuffle(batches)
    completed_ids: set[int] = set(done)
    total_written = documents
    started = time.time()

    def work(item: tuple[int, list[int]]) -> tuple[int, int, list[int]]:
        index, batch = item
        shard = os.path.join(shard_dir, f"part-{index:06d}.jsonl")
        written = 0
        completed: list[int] = []
        try:
            fetched = fetch_batch(batch, args.timeout)
        except ApiError as error:
            print(f"[warn] batch {index}: {error}", file=sys.stderr, flush=True)
            return index, 0, []
        with open(shard, "w", encoding="utf-8") as handle:
            for page in fetched:
                completed.append(page["id"])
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
                    "category": pages.get(str(page["id"]), ""),
                    "ts": page["ts"],
                }
                handle.write(json.dumps(record, ensure_ascii=False) + "\n")
                written += 1
        return index, written, completed

    finished_batches = 0
    total_batches = len(batches)
    with ThreadPoolExecutor(max_workers=args.threads) as pool:
        futures = {pool.submit(work, (i, batch)): i for i, batch in enumerate(batches)}
        for future in as_completed(futures):
            index, written, completed = future.result()
            total_written += written
            completed_ids.update(completed)
            finished_batches += 1
            if finished_batches % 5 == 0:
                save_state(state_path, completed_ids, total_written)
            elapsed = time.time() - started
            rate = total_written / elapsed * 60 if elapsed > 0 else 0
            print(
                f"[{elapsed:7.0f}s] batch={finished_batches}/{total_batches} "
                f"docs={total_written} pages_done={len(completed_ids)} rate={rate:.0f}/min",
                flush=True,
            )

    save_state(state_path, completed_ids, total_written)

    shards = sorted(
        os.path.join(shard_dir, name) for name in os.listdir(shard_dir) if name.endswith(".jsonl")
    )
    documents_path = os.path.join(args.out, "documents.jsonl")
    with open(documents_path, "w", encoding="utf-8") as out:
        for shard in shards:
            with open(shard, encoding="utf-8") as handle:
                for line in handle:
                    out.write(line)
    size = os.path.getsize(documents_path)
    print(f"готово: {total_written} документов, {size / 1e6:.1f} МБ, {documents_path}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
