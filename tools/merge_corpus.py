#!/usr/bin/env python3
"""Слияние источников в итоговый корпус (лаба 01).

Складывает JSONL-файлы в один, проверяя два условия, которые важны для
индекса:

  * id документов не повторяются: по id строится прямая ссылка docs.bin,
    и совпадение id склеило бы два разных документа в один;
  * каждый документ объявляет источник (source): по нему в отчёте видно,
    что источников не меньше двух.

Порядок документов сохраняется как есть: id не обязаны быть возрастающими,
индексатор это допускает.

    python3 tools/merge_corpus.py --out corpus/space/documents.jsonl \
        corpus/space/wiki_astro.jsonl corpus/space/astronet.jsonl
"""
from __future__ import annotations

import argparse
import json
import sys
from collections import Counter


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("inputs", nargs="+")
    parser.add_argument("--out", required=True)
    parser.add_argument("--min-chars", type=int, default=600)
    args = parser.parse_args()

    seen: set[int] = set()
    sources: Counter[str] = Counter()
    written = 0
    skipped_dup = skipped_short = 0
    chars = 0

    with open(args.out, "w", encoding="utf-8") as out:
        for path in args.inputs:
            with open(path, encoding="utf-8") as handle:
                for line in handle:
                    record = json.loads(line)
                    doc_id = int(record["id"])
                    if doc_id in seen:
                        skipped_dup += 1
                        continue
                    text = record.get("text", "")
                    if len(text) < args.min_chars:
                        skipped_short += 1
                        continue
                    seen.add(doc_id)
                    sources[record.get("source") or "unknown"] += 1
                    chars += len(text)
                    written += 1
                    out.write(json.dumps(record, ensure_ascii=False) + "\n")

    print(f"записано документов: {written}")
    print(f"пропущено повторов id: {skipped_dup}, коротких: {skipped_short}")
    if written:
        print(f"средний текст: {chars // written} символов, всего {chars / 1e6:.1f} МБ")
    print("источники:", dict(sources))
    if len(sources) < 2:
        print("ОШИБКА: источников меньше двух — требование лабы 01 не выполнено",
              file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
