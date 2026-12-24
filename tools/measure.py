#!/usr/bin/env python3
"""Замеры для отчётов (лабы 01, 03, 05, 07, 11, 13).

Все цифры, которые попадут в отчёт, должны воспроизводиться одной командой.
Скрипт прогоняет инструменты и складывает результат в `measurements.jsonl`,
чтобы перед защитой не восстанавливать значения по памяти.

    python3 tools/measure.py --corpus corpus/space/documents.jsonl --out data/index_raw
"""
from __future__ import annotations

import argparse
import json
import os
import subprocess
import sys
import time


def run(command: list[str], capture: bool = True) -> tuple[int, str, float]:
    started = time.time()
    completed = subprocess.run(command, capture_output=capture, text=True)
    elapsed = time.time() - started
    output = (completed.stdout or "") + (completed.stderr or "")
    return completed.returncode, output, elapsed


def parse_key_values(output: str) -> dict:
    """Разбирает строки вида `ключ=значение` из вывода ir_cli."""
    values: dict[str, str] = {}
    for line in output.splitlines():
        if "=" not in line:
            continue
        key, _, value = line.partition("=")
        key = key.strip()
        if " " in key or not key:
            continue
        values[key] = value.strip()
    return values


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--corpus", required=True)
    parser.add_argument("--out", required=True, help="каталог несжатого индекса (лаба 07)")
    parser.add_argument("--out-compressed", default="", help="каталог индекса VByte (лаба 11)")
    parser.add_argument("--work", default="")
    parser.add_argument("--jsonl", default="data/measurements.jsonl")
    parser.add_argument("--clip", default="corpus/corpus.txt",
                        help="файл-пример для замера токенизации (лаба 03)")
    args = parser.parse_args()

    binary = os.path.join("build", "ir_cli")
    if not os.path.exists(binary):
        print(f"нет бинарника {binary}: сначала соберите проект", file=sys.stderr)
        return 1
    work = args.work or os.path.join(args.out, "_work")
    os.makedirs(os.path.dirname(args.jsonl) or ".", exist_ok=True)

    def record(entry: dict) -> None:
        with open(args.jsonl, "a", encoding="utf-8") as handle:
            handle.write(json.dumps(entry, ensure_ascii=False) + "\n")
        print(json.dumps(entry, ensure_ascii=False))

    open(args.jsonl, "w", encoding="utf-8").close()

    corpus_bytes = os.path.getsize(args.corpus)
    documents = 0
    text_bytes = 0
    text_chars = 0
    with open(args.corpus, encoding="utf-8") as handle:
        for line in handle:
            if not line.strip():
                continue
            record_line = json.loads(line)
            text = record_line.get("text", "")
            documents += 1
            text_chars += len(text)
            text_bytes += len(text.encode("utf-8"))

    record({
        "lab": "01",
        "corpus": args.corpus,
        "corpus_bytes": corpus_bytes,
        "text_bytes": text_bytes,
        "text_chars": text_chars,
        "documents": documents,
        "average_text_bytes": round(text_bytes / documents, 1) if documents else 0,
        "average_text_chars": round(text_chars / documents, 1) if documents else 0,
        "ts": int(time.time()),
    })

    if os.path.exists(args.clip):
        code, output, elapsed = run([binary, "stats", args.clip])
        values = parse_key_values(output)
        record({
            "lab": "03",
            "file": args.clip,
            "file_bytes": os.path.getsize(args.clip),
            "seconds": round(elapsed, 4),
            "kilobytes_per_second": round(os.path.getsize(args.clip) / 1024.0 / elapsed, 1)
            if elapsed > 0 else 0,
            **values,
        })

    if os.path.exists(args.out):
        total = 0
        sizes = {}
        for name in sorted(os.listdir(args.out)):
            path = os.path.join(args.out, name)
            if os.path.isfile(path):
                sizes[name] = os.path.getsize(path)
                total += sizes[name]
        code, output, elapsed = run([binary, "info", args.out])
        record({"lab": "07", "index_dir": args.out, "files": sizes, "total_bytes": total,
                "info": parse_key_values(output), "ts": int(time.time())})

    if args.out_compressed and os.path.exists(args.out_compressed):
        raw_postings = os.path.getsize(os.path.join(args.out, "postings.bin"))
        packed_postings = os.path.getsize(os.path.join(args.out_compressed, "postings.bin"))
        record({
            "lab": "11",
            "postings_raw_bytes": raw_postings,
            "postings_vbyte_bytes": packed_postings,
            "compression_ratio": round(raw_postings / packed_postings, 3)
            if packed_postings else 0,
            "ts": int(time.time()),
        })

    if os.path.exists(args.out):
        code, output, elapsed = run([binary, "norms", args.out])
        record({"lab": "13", "step": "norms", "seconds": round(elapsed, 3),
                **parse_key_values(output)})
    return 0


if __name__ == "__main__":
    sys.exit(main())
