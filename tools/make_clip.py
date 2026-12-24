#!/usr/bin/env python3
"""Сборка текстового файла-примера для замеров токенизации (лаба 03).

Полный корпус — это JSONL на сотни мегабайт; для замера скорости токенизации
нужен один связный текстовый файл, на котором видно зависимость времени от
объёма. Скрипт берёт первые N документов и склеивает их чистый текст.

    python3 tools/make_clip.py --corpus corpus/space/documents.jsonl \\
        --out corpus/corpus.txt --documents 200
"""
from __future__ import annotations

import argparse
import json
import sys


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--corpus", required=True)
    parser.add_argument("--out", required=True)
    parser.add_argument("--documents", type=int, default=200)
    parser.add_argument("--max-chars", type=int, default=2_000_000,
                        help="обрезать файл по размеру, чтобы замер шёл секунды, а не минуты")
    args = parser.parse_args()

    written = 0
    documents = 0
    with open(args.out, "w", encoding="utf-8") as out:
        with open(args.corpus, "r", encoding="utf-8") as handle:
            for line in handle:
                if documents >= args.documents or written >= args.max_chars:
                    break
                record = json.loads(line)
                text = record.get("text", "")
                if not text:
                    continue
                out.write(text)
                out.write("\n\n")
                written += len(text) + 2
                documents += 1
    print(f"документов {documents}, символов {written} -> {args.out}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
