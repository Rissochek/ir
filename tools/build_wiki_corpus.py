#!/usr/bin/env python3
"""Отбор тематических статей Википедии из выгрузки categorylinks (лаба 01).

Почему не обход дерева категорий в ширину. Категории Википедии связаны не по
смыслу: от «Астрономии» обход за 5-9 шагов приходит к «Авиации», «Аниме» и
«Футболу». Проверено на практике — такой обход даёт 70% мусора.

Здесь другая стратегия: категория считается тематической, если её НАЗВАНИЕ
содержит астрономический корень и не содержит заведомо чужого
(«премия», «фильм», «клуб»). Статья попадает в корпус, если она лежит хотя бы
в одной такой категории и прошла текстовую проверку. Это даёт ~34 тысячи
кандидатов, из которых текстовая ступень отсекает остаток.

Вход: members.tsv (категория \t тип \t id) и текст статей в documents.jsonl.
Выход: отобранный JSONL.

    python3 tools/build_wiki_corpus.py --members corpus/space/members.tsv \
        --documents corpus/space/documents_all.jsonl \
        --out corpus/space/wiki_clean.jsonl
"""
from __future__ import annotations

import argparse
import json
import os
import re
import sys
from collections import Counter


RE_CAT_TOPIC = re.compile(
    r"(астроном|астрофизик|астрометр|звёзд|звезд|планет|галакт|туманност|"
    r"космонавт|космонавтик|космологи|космогони|космическ|телескоп|обсерватори|"
    r"комет|астероид|метеор|созвезд|сверхнов|пульсар|квазар|экзопланет|"
    r"солнечн|лунн|селено|межзвёздн|межпланетн|орбит|небесн|зодиак|"
    r"планетоход|астронавт|космодром)", re.I)


RE_CAT_BAD = re.compile(
    r"(преми|орден|медал|награжд|фильм|сериал|мультфильм|игр[аы]|аниме|манга|"
    r"клуб|чемпионат|турнир|кубок|авиа|футбол|хоккей|альбом|песн|"
    r"персоналии|списки|список|родившиеся|умершие|похороненные|шаблон|"
    r"изображени|картин|википедия|портал|проект|архив|категория|"
    r"статьи_|страницы,|незавершённые|текущие|ожидаемые)", re.I)


RE_TEXT_TOPIC = re.compile(
    r"(астроном|астрофизик|звезд|звёзд|планет|галакт|туманн|космонавт|"
    r"космологи|телескоп|орбит|спутник|комет|астероид|метеор|созвезд|"
    r"сверхнов|пульсар|квазар|экзопланет|солнечн|лунн|ракет|небесн|вселенн)", re.I)

RE_TITLE_BAD = re.compile(
    r"(\d{1,2}\s+(января|февраля|марта|апреля|мая|июня|июля|августа|"
    r"сентября|октября|ноября|декабря)\s*$|"
    r"\((фильм|телефильм|сериал|мультфильм|игра|песня|альбом|книга)\b|"
    r"(премия|кинопремия|орден|медаль)\b)", re.I)


def topic_ids(members_path: str) -> set[int]:
    ids: set[int] = set()
    with open(members_path, encoding="utf-8") as handle:
        for line in handle:
            parts = line.rstrip("\n").split("\t")
            if len(parts) != 3 or parts[1] != "page":
                continue
            category = parts[0]
            if not RE_CAT_TOPIC.search(category):
                continue
            if RE_CAT_BAD.search(category):
                continue
            try:
                ids.add(int(parts[2]))
            except ValueError:
                continue
    return ids


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--members", required=True)
    parser.add_argument("--documents", required=True)
    parser.add_argument("--out", required=True)
    parser.add_argument("--min-chars", type=int, default=1200)
    parser.add_argument("--min-density", type=float, default=1.5,
                        help="тематических слов на 1000 символов текста")
    args = parser.parse_args()

    wanted = topic_ids(args.members)
    print(f"статей в тематических категориях: {len(wanted)}", flush=True)

    kept = 0
    reasons: Counter[str] = Counter()
    sources: Counter[str] = Counter()
    chars = 0

    with open(args.documents, encoding="utf-8") as src, \
            open(args.out, "w", encoding="utf-8") as dst:
        for line in src:
            record = json.loads(line)
            try:
                doc_id = int(record["id"])
            except (KeyError, ValueError):
                reasons["без id"] += 1
                continue
            if doc_id not in wanted:
                reasons["не в категории"] += 1
                continue
            text = record.get("text", "")
            if len(text) < args.min_chars:
                reasons["короткая"] += 1
                continue
            if RE_TITLE_BAD.search(record.get("title", "")):
                reasons["заголовок"] += 1
                continue
            hits = len(RE_TEXT_TOPIC.findall(text))
            density = hits * 1000.0 / len(text)
            if density < args.min_density:
                reasons["низкая плотность"] += 1
                continue
            kept += 1
            chars += len(text)
            sources[record.get("source") or "unknown"] += 1
            dst.write(json.dumps(record, ensure_ascii=False) + "\n")

    print(f"оставлено {kept} документов, {chars / 1e6:.1f} МБ текста, "
          f"средний {chars // max(kept, 1)} символов")
    for reason, count in reasons.most_common():
        print(f"  отброшено ({reason}): {count}")
    print("источники:", dict(sources))
    if kept < 30000:
        print(f"ВНИМАНИЕ: {kept} < 30000", file=sys.stderr)
    return 0


if __name__ == "__main__":
    sys.exit(main())
