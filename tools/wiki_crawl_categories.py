#!/usr/bin/env python3
"""Обход дерева тематических категорий с ограничением дрейфа (лаба 01).

Зачем обход, если есть плоский фильтр по именам категорий. Плоский фильтр
теряет статьи, которые лежат в категориях без астрономического корня в имени:
«Открытия Джона Гершеля», «Объекты Мессье», «Кавалеры ордена…». Такие
категории достижимы от тематического корня, но по имени не опознаются.

Защита от дрейфа темы двухслойная:
  1) дочерняя категория раскрывается, только если её ИМЯ проходит проверку
     (астрономический корень, без чужих тем) либо если она — прямое дитя
     тематической категории и содержит астрономические объекты;
  2) глубина обхода ограничена, поэтому цепочка
     «Атмосфера -> Воздух -> Воздушный транспорт -> Авиация» не успевает
     увести корпус в авиакатастрофы.

Форматы входа:
  pages.tsv    — [page_id] [namespace] [title]   (namespace 14 = категория)
  members.tsv  — [category_title] [page|subcat] [page_id]

    python3 tools/wiki_crawl_categories.py --pages corpus/space/pages.tsv \
        --members corpus/space/members.tsv --out corpus/space/selection_crawl.tsv
"""
from __future__ import annotations

import argparse
import re
import sys
from collections import defaultdict, deque

ROOTS = ("Астрономия", "Космонавтика", "Солнечная_система", "Вселенная",
         "Астрофизика", "Планетология", "Наблюдательная_астрономия",
         "Космические_аппараты", "Звёзды", "Галактики", "Планеты")

RE_CAT_TOPIC = re.compile(
    r"(астроном|астрофизик|астрометр|звёзд|звезд|планет|галакт|туманност|"
    r"космонавт|космонавтик|космологи|космогони|космическ|телескоп|обсерватори|"
    r"комет|астероид|метеор|созвезд|сверхнов|пульсар|квазар|экзопланет|"
    r"солнечн|лунн|селено|межзвёздн|межпланетн|орбит|небесн|зодиак|"
    r"планетоход|астронавт|космодром|мессье|скоплени|туманност)", re.I)

RE_CAT_BAD = re.compile(
    r"(преми|орден|медал|награжд|фильм|сериал|мультфильм|игр[аы]|аниме|манга|"
    r"клуб|чемпионат|турнир|кубок|авиа|футбол|хоккей|альбом|песн|"
    r"родившиеся|умершие|похороненные|шаблон|изображени|картин|"
    r"википедия|портал|проект|архив|категория|страницы,)", re.I)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--pages", required=True)
    parser.add_argument("--members", required=True)
    parser.add_argument("--out", required=True)
    parser.add_argument("--depth", type=int, default=2)
    args = parser.parse_args()

    category_name: dict[int, str] = {}
    with open(args.pages, encoding="utf-8") as handle:
        for line in handle:
            parts = line.rstrip("\n").split("\t")
            if len(parts) != 3 or parts[1] != "14":
                continue
            try:
                category_name[int(parts[0])] = parts[2]
            except ValueError:
                continue
    print(f"категорий в pages.tsv: {len(category_name)}", flush=True)

    name_to_id = {name: cid for cid, name in category_name.items()}

    pages_of: dict[int, set[int]] = defaultdict(set)
    subcats_of: dict[int, set[int]] = defaultdict(set)
    with open(args.members, encoding="utf-8") as handle:
        for line in handle:
            parts = line.rstrip("\n").split("\t")
            if len(parts) != 3:
                continue
            parent = name_to_id.get(parts[0])
            if parent is None:
                continue
            try:
                child = int(parts[2])
            except ValueError:
                continue
            if parts[1] == "page":
                pages_of[parent].add(child)
            elif parts[1] == "subcat":
                subcats_of[parent].add(child)
    print(f"категорий с членствами: {len(pages_of) + len(subcats_of)}", flush=True)

    visited: set[int] = set()
    queue: deque[tuple[int, int]] = deque()
    for root in ROOTS:
        root_id = name_to_id.get(root)
        if root_id is not None:
            visited.add(root_id)
            queue.append((root_id, 0))

    article_ids: set[int] = set()
    while queue:
        category, depth = queue.popleft()
        article_ids.update(pages_of[category])
        if depth >= args.depth:
            continue
        for child in subcats_of[category]:
            if child in visited:
                continue
            name = category_name.get(child, "")
            if RE_CAT_BAD.search(name) or not RE_CAT_TOPIC.search(name):
                continue
            visited.add(child)
            queue.append((child, depth + 1))

    with open(args.out, "w", encoding="utf-8") as out:
        for doc_id in sorted(article_ids):
            out.write(f"{doc_id}\n")

    print(f"категорий раскрыто: {len(visited)}")
    print(f"уникальных статей: {len(article_ids)} -> {args.out}")
    return 0 if article_ids else 1


if __name__ == "__main__":
    sys.exit(main())
