#!/usr/bin/env python3
"""Единый конвейер корпуса: обход категорий + выкачка текста, один запуск.

Всё состояние (очередь категорий, набор id, обработанные страницы) пишется на
диск после каждой пачки, поэтому процесс можно прерывать и продолжать.

  python3 tools/build_corpus.py \\
      --roots "Категория:Астрономия" "Категория:Космонавтика" \\
      --out corpus/space --target 32000

Файлы в --out:
  state.json      — состояние конвейера (очередь, seen, pages, done)
  documents.jsonl — итоговый корпус (собирается на финальном шаге)
  shards/         — сырые ответы API по пачкам (WAL, не теряется при обрыве)
  corpus.csv      — сводка для отчёта лабы 01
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
from concurrent.futures import ThreadPoolExecutor

API = "https://ru.wikipedia.org/w/api.php"
USER_AGENT = (
    "IRLabStudent/1.0 (MAI information-retrieval course lab; "
    "contact: student@example.invalid) python-urllib"
)


RE_COMMENT = re.compile(r"<!--.*?-->", re.DOTALL)
RE_REF = re.compile(r"<ref[^>]*>.*?</ref>", re.DOTALL | re.IGNORECASE)
RE_REF_SELF = re.compile(r"<ref[^>]*/>", re.IGNORECASE)
RE_TABLE = re.compile(r"\{\|.*?\|\}", re.DOTALL)
RE_TEMPLATE = re.compile(r"\{\{[^{}]*\}\}")
RE_LINK = re.compile(r"\[\[([^\]|#]+)(?:#[^\]|]*)?(?:\|([^\]]*))?\]\]")
RE_EXTERNAL = re.compile(r"\[https?://[^\]]*\]")
RE_HEADING = re.compile(r"^=+\s*(.*?)\s*=+\s*$", re.MULTILINE)
RE_TAG = re.compile(r"<[^>]+>")
RE_QUOTES = re.compile(r"'{2,}")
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
    """Грубое извлечение текста: цель — поток слов для индексации, не разметка."""
    text = RE_COMMENT.sub(" ", text)
    text = RE_REF.sub(" ", text)
    text = RE_REF_SELF.sub(" ", text)
    text = RE_TABLE.sub(" ", text)
    for _ in range(8):
        stripped = RE_TEMPLATE.sub(" ", text)
        if stripped == text:
            break
        text = stripped
    text = RE_LINK.sub(lambda m: m.group(2) or m.group(1), text)
    text = RE_EXTERNAL.sub(" ", text)
    text = RE_HEADING.sub(lambda m: "\n" + m.group(1) + "\n", text)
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


def api_request(params: dict, timeout: float, attempts: int = 5) -> dict:
    payload = dict(params)
    payload.setdefault("format", "json")
    payload.setdefault("formatversion", "2")
    url = API + "?" + urllib.parse.urlencode(payload)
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
            if error.code in (429, 500, 502, 503, 504):
                time.sleep(1.2 * (attempt + 1) + random.random())
                continue
            return {}
        except (urllib.error.URLError, TimeoutError, OSError, json.JSONDecodeError):
            time.sleep(1.0 * (attempt + 1) + random.random())
    return {}


def category_members(category: str, timeout: float):
    article_ids: list[int] = []
    subcategories: list[str] = []
    continuation: dict = {}
    while True:
        params = {
            "action": "query",
            "list": "categorymembers",
            "cmtitle": category,
            "cmlimit": "500",
            "cmtype": "subcat|page",
        }
        params.update(continuation)
        data = api_request(params, timeout)
        if not data or "query" not in data:
            return None
        for member in data["query"].get("categorymembers", []):
            if member["ns"] == 14:
                subcategories.append(member["title"])
            elif member["ns"] == 0:
                article_ids.append(member["pageid"])
        if "continue" in data:
            continuation = data["continue"]
        else:
            return article_ids, subcategories


def fetch_pages(batch: list[int], timeout: float):
    data = api_request(
        {
            "action": "query",
            "pageids": "|".join(str(x) for x in batch),
            "prop": "revisions|info",
            "rvprop": "content|timestamp",
            "rvslots": "main",
            "inprop": "url",
        },
        timeout,
    )
    if not data or "query" not in data:
        return None
    pages = []
    for page in data["query"].get("pages", []):
        revisions = page.get("revisions") or []
        if not revisions or page.get("missing"):
            continue
        content = revisions[0].get("slots", {}).get("main", {}).get("content") or ""
        pages.append(
            {
                "id": page["pageid"],
                "title": page["title"],
                "url": page.get("fullurl"),
                "wikitext": content,
                "ts": revisions[0].get("timestamp", ""),
            }
        )
    return pages


def load_state(path: str, roots: list[str]) -> dict:
    if os.path.exists(path):
        try:
            with open(path, encoding="utf-8") as handle:
                state = json.load(handle)
            state["queue"] = list(state.get("queue", []))
            state["seen"] = set(state.get("seen", []))
            state["pages"] = dict(state.get("pages", {}))
            state["done"] = set(int(x) for x in state.get("done", []))
            return state
        except (OSError, json.JSONDecodeError):
            pass
    return {"queue": list(roots), "seen": set(roots), "pages": {}, "done": set()}


def save_state(path: str, state: dict) -> None:
    tmp = path + ".tmp"
    with open(tmp, "w", encoding="utf-8") as handle:
        json.dump(
            {
                "queue": state["queue"],
                "seen": sorted(state["seen"]),
                "pages": state["pages"],
                "done": sorted(state["done"]),
            },
            handle,
            ensure_ascii=False,
        )
    os.replace(tmp, path)


def crawl_step(state: dict, args, pool: ThreadPoolExecutor) -> int:
    """Одна пачка категорий. Возвращает число новых статей."""
    chunk = [state["queue"].pop() for _ in range(min(args.chunk, len(state["queue"])))]
    results = list(pool.map(lambda c: category_members(c, args.timeout), chunk))
    new_articles = 0
    failed = []
    for category, result in zip(chunk, results):
        if result is None:
            failed.append(category)
            continue
        article_ids, subcategories = result
        for page_id in article_ids:
            if str(page_id) not in state["pages"]:
                new_articles += 1
            state["pages"].setdefault(str(page_id), category)
        for sub in subcategories:
            if sub not in state["seen"]:
                state["seen"].add(sub)
                state["queue"].append(sub)
    state["queue"].extend(failed)
    return new_articles


def fetch_step(state: dict, args, pool: ThreadPoolExecutor) -> int:
    """Одна пачка страниц. Возвращает число новых документов."""
    pending = [int(x) for x in state["pages"].keys() if int(x) not in state["done"]]
    if not pending:
        return 0
    batch = pending[: args.batch]
    pages = fetch_pages(batch, args.timeout)
    if pages is None:
        return 0
    written = 0
    shard = os.path.join(args.out, "shards", f"batch-{int(time.time()*1000)}.jsonl")
    with open(shard, "w", encoding="utf-8") as handle:
        for page in pages:
            state["done"].add(page["id"])
            text = wikitext_to_plain(page["wikitext"])
            if len(text) < args.min_chars:
                continue
            record = {
                "id": page["id"],
                "url": page["url"]
                or "https://ru.wikipedia.org/wiki/"
                + urllib.parse.quote(page["title"].replace(" ", "_")),
                "title": page["title"],
                "text": text,
                "wikitext_len": len(page["wikitext"]),
                "text_len": len(text),
                "source": "ru.wikipedia.org",
                "category": state["pages"].get(str(page["id"]), ""),
                "ts": page["ts"],
            }
            handle.write(json.dumps(record, ensure_ascii=False) + "\n")
            written += 1
    return written


def count_documents(out: str) -> int:
    total = 0
    shard_dir = os.path.join(out, "shards")
    if not os.path.isdir(shard_dir):
        return 0
    for name in os.listdir(shard_dir):
        if name.endswith(".jsonl"):
            with open(os.path.join(shard_dir, name), encoding="utf-8") as handle:
                total += sum(1 for _ in handle)
    return total


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--roots", nargs="+", required=True)
    parser.add_argument("--out", required=True)
    parser.add_argument("--target", type=int, default=32000,
                        help="целевое число документов: после него обход останавливается")
    parser.add_argument("--min-chars", type=int, default=3000,
                        help="минимальная длина чистого текста (несколько тысяч слов ≈ 20k байт)")
    parser.add_argument("--chunk", type=int, default=25, help="категорий за шаг")
    parser.add_argument("--batch", type=int, default=25, help="страниц контента за шаг")
    parser.add_argument("--threads", type=int, default=4)
    parser.add_argument("--timeout", type=float, default=20.0)
    parser.add_argument("--max-seconds", type=float, default=0, help="0 — без лимита")
    args = parser.parse_args()

    os.makedirs(os.path.join(args.out, "shards"), exist_ok=True)
    state_path = os.path.join(args.out, "state.json")
    state = load_state(state_path, args.roots)
    documents = count_documents(args.out)
    started = time.time()
    print(f"старт: очередь={len(state['queue'])} категорий={len(state['seen'])} "
          f"страниц={len(state['pages'])} готово_документов={documents}", flush=True)

    with ThreadPoolExecutor(max_workers=args.threads) as pool:
        stale_rounds = 0
        while True:
            if args.max_seconds and time.time() - started > args.max_seconds:
                print("остановка по лимиту времени", flush=True)
                break
            if documents >= args.target:
                print(f"цель достигнута: {documents} документов", flush=True)
                break

            if state["queue"]:
                before = len(state["pages"])
                crawl_step_articles = crawl_step(state, args, pool)
                save_state(state_path, state)
                print(f"[{time.time()-started:6.0f}s] категории: очередь={len(state['queue'])} "
                      f"страниц={len(state['pages'])} (+{crawl_step_articles})", flush=True)
                if len(state["pages"]) == before:
                    stale_rounds += 1
                else:
                    stale_rounds = 0
                if stale_rounds > 200:
                    print("очередь категорий не даёт новых статей, переход к контенту", flush=True)
                    state["queue"].clear()
                if documents + len(state["done"]) < args.target and state["queue"]:
                    if len(state["pages"]) - len(state["done"]) < args.batch * 4:
                        continue
            else:
                written = fetch_step(state, args, pool)
                if written == 0:
                    pending = len(state["pages"]) - len(state["done"])
                    if pending == 0:
                        print("контент закончился", flush=True)
                        break
                    continue
                documents += written
                save_state(state_path, state)
                print(f"[{time.time()-started:6.0f}s] контент: +{written} документов "
                      f"(всего {documents}, обработано {len(state['done'])}/{len(state['pages'])})",
                      flush=True)
                continue

            if len(state["pages"]) - len(state["done"]) >= args.batch:
                written = fetch_step(state, args, pool)
                documents += written
                save_state(state_path, state)
                print(f"[{time.time()-started:6.0f}s] контент: +{written} (всего {documents})",
                      flush=True)

    save_state(state_path, state)

    shard_dir = os.path.join(args.out, "shards")
    shards = sorted(os.path.join(shard_dir, n) for n in os.listdir(shard_dir) if n.endswith(".jsonl"))
    documents_path = os.path.join(args.out, "documents.jsonl")
    total_bytes = 0
    total_docs = 0
    with open(documents_path, "w", encoding="utf-8") as out:
        for shard in shards:
            with open(shard, encoding="utf-8") as handle:
                for line in handle:
                    out.write(line)
                    total_docs += 1
                    total_bytes += len(line)
    print(f"итог: {total_docs} документов, {total_bytes/1e6:.1f} МБ текста", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
