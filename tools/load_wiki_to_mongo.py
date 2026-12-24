#!/usr/bin/env python3
"""Кладёт статьи Википедии из дампа в MongoDB ir_econ.documents.

Корпус Википедии собирался из дампа, а не обходом HTML. Поэтому в поле html
пишется сырая вики-разметка страницы, а clean_text берётся из уже очищенного
JSONL. Набор документов задаётся corpus/econ/wiki_wide.jsonl: в базу попадают
только те id, которые уже есть в корпусе.
"""
from __future__ import annotations

import argparse
import bz2
import hashlib
import html
import json
import os
import sys
import time

from pymongo import MongoClient, UpdateOne
from pymongo.errors import BulkWriteError, DocumentTooLarge

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def load_corpus(path: str) -> dict[int, dict]:
    docs: dict[int, dict] = {}
    with open(path, encoding="utf-8") as handle:
        for line in handle:
            rec = json.loads(line)
            docs[int(rec["id"])] = rec
    return docs


def parse_tag(block: str, open_tag: str, close_tag: str) -> str:
    start = block.find(open_tag)
    if start < 0:
        return ""
    start = block.find(">", start)
    if start < 0:
        return ""
    end = block.find(close_tag, start)
    if end < 0:
        return ""
    return block[start + 1 : end]


def iter_pages(handle):
    buffer = ""
    keep = 6
    while True:
        chunk = handle.read(1 << 20)
        if chunk:
            buffer += chunk
        while True:
            open_at = buffer.find("<page>")
            if open_at < 0:
                if not chunk:
                    return
                buffer = buffer[-keep:] if len(buffer) > keep else buffer
                break
            close_at = buffer.find("</page>", open_at)
            if close_at < 0:
                if open_at > 0:
                    buffer = buffer[open_at:]
                if not chunk:
                    return
                break
            yield buffer[open_at + 6 : close_at]
            buffer = buffer[close_at + 7 :]
        if not chunk:
            return


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--dump", default=os.path.join(ROOT, "data/dumps/ruwiki-latest-pages-articles-multistream.xml.bz2"))
    parser.add_argument("--corpus", default=os.path.join(ROOT, "corpus/econ/wiki_wide.jsonl"))
    parser.add_argument("--mongo", default="mongodb://localhost:27017")
    parser.add_argument("--db", default="ir_econ")
    parser.add_argument("--stdin", action="store_true", help="читать уже распакованный XML из stdin")
    args = parser.parse_args()

    print("[wiki] читаю корпус", args.corpus, flush=True)
    corpus = load_corpus(args.corpus)
    wanted = set(corpus)
    print(f"[wiki] в корпусе {len(corpus)} статей", flush=True)
    fetched_at = int(os.path.getmtime(args.dump))
    client = MongoClient(args.mongo, serverSelectionTimeoutMS=5000)
    col = client[args.db]["documents"]

    seen = 0
    written = 0
    failed = 0
    ops: list[UpdateOne] = []
    started = time.time()
    if args.stdin:
        sys.stdin.reconfigure(encoding="utf-8", errors="replace")
        handle = sys.stdin
    else:
        handle = bz2.open(args.dump, "rt", encoding="utf-8", errors="replace")

    def write_one(op: UpdateOne) -> bool:
        try:
            col.bulk_write([op], ordered=False)
            return True
        except (DocumentTooLarge, BulkWriteError) as exc:
            print("[wiki] не записался документ", op._filter, exc, flush=True)
            return False

    def flush() -> None:
        nonlocal ops, written, failed
        if not ops:
            return
        try:
            col.bulk_write(ops, ordered=False)
            written += len(ops)
        except (DocumentTooLarge, BulkWriteError):
            for op in ops:
                if write_one(op):
                    written += 1
                else:
                    failed += 1
        ops = []

    try:
        for block in iter_pages(handle):
            seen += 1
            if seen % 200000 == 0:
                elapsed = time.time() - started
                print(
                    f"[wiki] страниц дампа {seen}, записано {written}, осталось {len(wanted)}, {elapsed:.0f} с",
                    flush=True,
                )
            id_text = parse_tag(block, "<id>", "</id>")
            if not id_text.isdigit():
                continue
            page_id = int(id_text)
            if page_id not in wanted:
                continue
            raw = html.unescape(parse_tag(block, "<text", "</text>"))
            rec = corpus[page_id]
            digest = hashlib.sha256(raw.encode("utf-8", "replace")).hexdigest()
            ops.append(
                UpdateOne(
                    {"url": rec["url"]},
                    {
                        "$set": {
                            "url": rec["url"],
                            "html": raw,
                            "clean_text": rec["text"],
                            "title": rec["title"],
                            "source": "ru.wikipedia.org",
                            "fetched_at": fetched_at,
                            "hash": digest,
                        }
                    },
                    upsert=True,
                )
            )
            wanted.remove(page_id)
            if len(ops) >= 100:
                flush()
            if written and written % 5000 == 0 and not ops:
                elapsed = time.time() - started
                print(f"[wiki] записано {written}, страниц дампа {seen}, {elapsed:.0f} с", flush=True)
            if not wanted:
                break
    finally:
        if handle is not sys.stdin:
            handle.close()

    flush()
    print(
        f"[wiki] готово: записано {written}, не найдено в дампе {len(wanted)}, "
        f"ошибок записи {failed}, страниц просмотрено {seen}",
        flush=True,
    )
    if wanted or failed:
        sample = list(wanted)[:5]
        print("[wiki] примеры пропавших id:", sample)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
