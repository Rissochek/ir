#!/usr/bin/env python3
"""Расширенный отбор id статей: категория тематическая по названию.

Отличие от wiki_selection.py: служебные категории («Статьи об астрономии»,
«Незавершённые статьи о звёздах») НЕ отсекаются — они содержат тематические
статьи, а качество проверяет текстовая ступень. Отсекаются только заведомо
чужие темы (фильмы, клубы, премии) и категории-агрегаторы.

    python3 tools/wiki_selection_wide.py --members corpus/space/members.tsv \
        --out corpus/space/selection_wide.tsv
"""
from __future__ import annotations

import argparse
import re
import sys

RE_CAT_TOPIC = re.compile(
    r"(астроном|астрофизик|астрометр|звёзд|звезд|планет|галакт|туманност|"
    r"космонавт|космонавтик|космологи|космогони|космическ|телескоп|обсерватори|"
    r"комет|астероид|метеор|созвезд|сверхнов|пульсар|квазар|экзопланет|"
    r"солнечн|лунн|селено|межзвёздн|межпланетн|орбит|небесн|зодиак|"
    r"планетоход|астронавт|космодром)", re.I)

RE_CAT_BAD = re.compile(
    r"(преми|орден|медал|награжд|фильм|сериал|мультфильм|игр[аы]|аниме|манга|"
    r"клуб|чемпионат|турнир|кубок|авиа|футбол|хоккей|альбом|песн|"
    r"родившиеся|умершие|похороненные|шаблон|изображени|картин|"
    r"википедия|портал|проект|архив|категория|страницы,)", re.I)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--members", required=True)
    parser.add_argument("--out", required=True)
    args = parser.parse_args()

    ids: set[int] = set()
    memberships = 0
    with open(args.members, encoding="utf-8") as handle:
        for line in handle:
            parts = line.rstrip("\n").split("\t")
            if len(parts) != 3 or parts[1] != "page":
                continue
            category = parts[0]
            if not RE_CAT_TOPIC.search(category) or RE_CAT_BAD.search(category):
                continue
            memberships += 1
            try:
                ids.add(int(parts[2]))
            except ValueError:
                continue

    with open(args.out, "w", encoding="utf-8") as out:
        for doc_id in sorted(ids):
            out.write(f"{doc_id}\n")

    print(f"членств в тематических категориях: {memberships}")
    print(f"уникальных статей: {len(ids)} -> {args.out}")
    return 0 if ids else 1


if __name__ == "__main__":
    sys.exit(main())
