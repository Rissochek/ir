#!/usr/bin/env python3
"""Отбор статей тематического корпуса из SQL-дампов Википедии (лаба 01).

Почему не «обход дерева категорий в лоб»: категории Википедии связаны не только
по смыслу. Обход от «Астрономии» уходит по цепочке
  Астрономия -> Астрономические объекты -> Оболочки астрономических объектов
  -> Атмосфера -> Воздух -> Воздушный транспорт -> Авиация -> ...
и на глубине 5-9 уровней приносит авиакатастрофы, аниме и города.

Отбор поэтому двухступенчатый:
  1) категориальная ступень (полнота): обход дерева с обрезкой служебных
     категорий, агрегаторов («по алфавиту», «Родившиеся …») и чужих тем;
  2) текстовая ступень (точность): статья остаётся, только если плотность
     астрономической лексики в её тексте выше порога. Название категории —
     слабый признак: «Фабрика звёзд» и «Игроки ФК «Црвена звезда»» тоже
     содержат «звезда», а текст статьи такой шум отсекает.

Запуск:
    python3 tools/select_corpus.py --dump-dir data/dumps --out corpus/space
    # извлечение текста: bzip2 -dc ... | ./build/dump_extract --selection ...
    python3 tools/select_corpus.py --filter-jsonl corpus/space/documents.jsonl \
        --out corpus/space --target 36000
"""
from __future__ import annotations

import argparse
import gzip
import json
import os
import re
import sys
from collections import Counter, defaultdict, deque

RE_PAGE_ROW = re.compile(rb"\((\d+),(\d+),'((?:[^'\\]|\\.|'')*)'")
RE_LINKTARGET_ROW = re.compile(rb"\((\d+),(\d+),'((?:[^'\\]|\\.)*)'")
RE_CATEGORYLINK = re.compile(
    rb"\((\d+),'(?:[^'\\]|\\.)*','[^']*','(?:[^'\\]|\\.)*','(\w+)',\d+,(\d+)\)"
)


def _unescape_sql(raw: str) -> str:
    """Раскрывает экранирование MySQL: \\' \\" \\\\ и '' (удвоенная кавычка)."""
    out: list[str] = []
    i = 0
    while i < len(raw):
        ch = raw[i]
        if ch == "\\" and i + 1 < len(raw):
            out.append({"n": "\n", "t": "\t", "r": "\r", "0": "\0"}.get(raw[i + 1], raw[i + 1]))
            i += 2
            continue
        if ch == "'" and i + 1 < len(raw) and raw[i + 1] == "'":
            out.append("'")
            i += 2
            continue
        out.append(ch)
        i += 1
    return "".join(out)


def _stream_rows(path: str, chunk_size: int = 1 << 22):
    """Отдаёт gzip-дамп кусками, выровненными по переводу строки.

    Распакованные дампы по 300 МБ не влезают в память целиком, а строки в них
    разделены \\n, поэтому режем по последнему переводу строки в буфере.
    """
    with gzip.open(path, "rb") as handle:
        buffer = b""
        while True:
            chunk = handle.read(chunk_size)
            if not chunk:
                break
            buffer += chunk
            last = buffer.rfind(b"\n")
            if last < 0:
                continue
            yield buffer[:last]
            buffer = buffer[last + 1 :]
        if buffer:
            yield buffer


def read_pages(path: str, on_page) -> int:
    """page.sql.gz -> (page_id, namespace, title) для пространств 0 и 14."""
    count = 0
    for data in _stream_rows(path):
        for match in RE_PAGE_ROW.finditer(data):
            namespace = int(match.group(2))
            if namespace not in (0, 14):
                continue
            title = _unescape_sql(match.group(3).decode("utf-8", "replace"))
            if title:
                on_page(int(match.group(1)), namespace, title)
                count += 1
    return count


def read_linktargets(path: str, on_link) -> int:
    """linktarget.sql.gz -> (id цели, пространство имён, заголовок)."""
    count = 0
    for data in _stream_rows(path):
        for match in RE_LINKTARGET_ROW.finditer(data):
            on_link(int(match.group(1)), int(match.group(2)),
                    _unescape_sql(match.group(3).decode("utf-8", "replace")))
            count += 1
    return count


def read_categorylinks(path: str, on_link) -> int:
    """categorylinks.sql.gz -> (страница, тип, id категории)."""
    count = 0
    for data in _stream_rows(path):
        for match in RE_CATEGORYLINK.finditer(data):
            on_link(int(match.group(1)), match.group(2).decode("ascii", "replace"),
                    int(match.group(3)))
            count += 1
    return count


SEED_CATEGORIES = """
Астрономия|Космонавтика|Астрофизика|Планетология|Космология|Космогония
Галактики|Звёзды|Созвездия|Планеты_Солнечной_системы|Астероиды|Кометы
Метеориты|Обсерватории|Телескопы|Экзопланеты|Космонавты|Астрономы
Ракеты-носители|Орбитальные_станции|Искусственные_спутники_Земли
Межпланетные_станции|Карликовые_планеты|Транснептуновые_объекты
Астрономические_явления|Астрономические_инструменты|Космические_программы
Астрономические_обсерватории|Лунные_кратеры|Метеорные_потоки
Радиоастрономия|Астрометрия|Небесная_механика|Переменные_звёзды
Двойные_звёзды|Шаровые_скопления|Рассеянные_скопления|Туманности
Межзвёздная_среда|Экзопланетология|Солнце|Луна|Марс|Юпитер|Сатурн|Венера
Меркурий|Нептун|Уран|Плутон|Космический_мусор|Космодромы
Спутниковая_навигация|Космическая_связь|Астрономические_каталоги
Звёздные_каталоги|Космические_агентства|Космическая_техника
Космические_технологии|Исследования_космоса|История_космонавтики
История_астрономии|Астрономические_объекты|Планетная_геология|Селенология
Нейтронные_звёзды|Чёрные_дыры|Активные_ядра_галактик|Скопления_галактик
Реликтовое_излучение|Тёмная_материя|Тёмная_энергия|Большой_взрыв
Организации_в_сфере_космоса|Ракетно-космическое_машиностроение
Космические_самолёты|Планетоходы|Спускаемые_аппараты|Спутниковые_платформы
Астрохимия|Астросейсмология|Физика_звёзд|Галактическая_астрономия
Квазары|Пульсары|Сверхновые_звёзды|Белые_карлики|Красные_гиганты
Коричневые_карлики|Астрономическое_программное_обеспечение
"""


RE_MAINTENANCE = re.compile(
    r"^(Википедия:|Списки?:|Список_|Изображения:|Персоналии:|Обсуждение"
    r"|Шаблон:|Файл:|Портал:|Проект:|Архив:|Инкубатор:|Модуль:"
    r"|Незавершённые|Текущие_события|Ожидаемые_события|Статьи_|Страницы,"
    r"|Родившиеся|Умершие|Похороненные|Награждённые|Кавалеры|Лауреаты"
    r"|Обладатели|К_|Дела_|Заготовки)",
    re.I,
)


RE_OFFTOPIC = re.compile(
    r"(футбол|хокке|баскетбол|волейбол|теннис|олимпи|чемпионат|кубок|биатлон"
    r"|лыж|пловц|боксёр|борц|дзюдо|регби|кёрлинг"
    r"|телеканал|телесериал|сериал|фильм|мультфильм|аниме|манга|альбом|песня"
    r"|сингл|игр[аы]$|игры$|компьютерные_игры|видеоигр"
    r"|вулкан|флора|фауна|птиц|насеком|рыб[аы]|млекопитающ|растени|гриб"
    r"|аэропорт|авиакомпани|авиакатастроф|авиационн|самолёт|вертолёт|лётчик"
    r"|летчик|авиаци|планер"
    r"|населённ|улиц|метро|губерн|округ|поселени|деревн|район|област"
    r"|партия|политик|революци|война|сражени|битв|восстани|переворот"
    r"|музыкант|композитор|певец|певиц|писател|поэт|художник|актёр|режиссёр"
    r"|скульптор|архитектор"
    r"|фантастик|фэнтези|телевидени|радиостанц|газет|журнал"
    r"|орден|медал|награжд|преми|кавалер|герб|флаг"
    r"|храм|церков|монастыр|мечеть|театр|музей|библиотек|памятник"
    r"|школ|институт|университет|колледж|лице"
    r"|железнодорож|автомобил|трамва|троллейбус|мост_|дорог)"
    r"|ФК_|_ФК|ФК$|Црвена_звезда|Фабрика_звёзд|Звёздные_войны"
    r"|Звёздный_путь|Звёздные_врата|Звёздный_городок|Красной_Звезды"
    r"|Красной_звезды|Белой_звезды|Военной_звезды|ордена_Звезды",
    re.I,
)

RE_AGGREGATOR = re.compile(r"(_по_алфавиту$|^Астрономические_объекты,_открытые)", re.I)


def seed_titles() -> list[str]:
    return [n.strip() for chunk in SEED_CATEGORIES.split("\n")
            for n in chunk.split("|") if n.strip()]


def build_links(members_path: str, category_ids: dict[int, str]):
    """Строит карту «категория -> подкатегории» и «название -> id».

    Список статей по категориям в память не кладём: пар «категория, статья»
    десятки миллионов, они не влезают. Статьи считаются отдельным проходом
    по members.tsv уже по готовому множеству категорий (см. count_articles).
    """
    title2id: dict[str, int] = {}
    for cid, name in category_ids.items():
        title2id.setdefault(name, cid)
    subcategories: dict[int, list[int]] = defaultdict(list)
    with open(members_path, "r", encoding="utf-8") as handle:
        for line in handle:
            parts = line.rstrip("\n").split("\t")
            if len(parts) != 3 or parts[1] != "subcat":
                continue
            parent = title2id.get(parts[0])
            if parent is None:
                continue
            try:
                child = int(parts[2])
            except ValueError:
                continue
            subcategories[parent].append(child)
    return title2id, subcategories, {}


def count_articles(members_path: str, title2id: dict[str, int],
                   accepted: set[int]) -> Counter:
    """Считает, в скольких принятых категориях лежит каждая статья."""
    score: Counter = Counter()
    with open(members_path, "r", encoding="utf-8") as handle:
        for line in handle:
            parts = line.rstrip("\n").split("\t")
            if len(parts) != 3 or parts[1] != "page":
                continue
            parent = title2id.get(parts[0])
            if parent is None or parent not in accepted:
                continue
            try:
                score[int(parts[2])] += 1
            except ValueError:
                continue
    return score


def walk_tree(seeds, subcategories, category_ids, max_depth: int) -> set[int]:
    accepted = set(seeds)
    depth = {cid: 0 for cid in seeds}
    queue = deque(seeds)
    while queue:
        node = queue.popleft()
        if depth[node] >= max_depth:
            continue
        for child in subcategories.get(node, ()):
            name = category_ids.get(child, "")
            if not name:
                continue
            if RE_MAINTENANCE.search(name) or RE_OFFTOPIC.search(name):
                continue
            if RE_AGGREGATOR.search(name):
                continue
            if child in depth:
                continue
            depth[child] = depth[node] + 1
            accepted.add(child)
            queue.append(child)
    return accepted


def category_stage(dump_dir: str, out_dir: str, max_depth: int) -> None:
    pages_path = os.path.join(out_dir, "pages.tsv")
    categories_path = os.path.join(out_dir, "categories.tsv")
    members_path = os.path.join(out_dir, "members.tsv")

    if not os.path.exists(pages_path):
        total = 0
        with open(pages_path, "w", encoding="utf-8") as out:
            def on_page(pid: int, ns: int, title: str) -> None:
                out.write(f"{pid}\t{ns}\t{title}\n")
            total = read_pages(os.path.join(dump_dir, "ruwiki-latest-page.sql.gz"), on_page)
        print(f"[1/4] страниц (ns 0 и 14): {total}", flush=True)
    else:
        print(f"[1/4] {pages_path} уже есть", flush=True)

    if not os.path.exists(categories_path):
        with open(categories_path, "w", encoding="utf-8") as out:
            def on_link(link_id: int, namespace: int, title: str) -> None:
                if namespace == 14:
                    out.write(f"{link_id}\t{title}\n")
            read_linktargets(os.path.join(dump_dir, "ruwiki-latest-linktarget.sql.gz"), on_link)
        print("[2/4] категории собраны", flush=True)
    else:
        print(f"[2/4] {categories_path} уже есть", flush=True)

    if not os.path.exists(members_path):
        category_titles: dict[int, str] = {}
        with open(categories_path, "r", encoding="utf-8") as handle:
            for line in handle:
                link_id, title = line.rstrip("\n").split("\t", 1)
                category_titles[int(link_id)] = title
        with open(members_path, "w", encoding="utf-8") as out:
            def on_link(page_id: int, link_type: str, target_id: int) -> None:
                title = category_titles.get(target_id)
                if title is not None and link_type in ("page", "subcat"):
                    out.write(f"{title}\t{link_type}\t{page_id}\n")
            read_categorylinks(os.path.join(dump_dir, "ruwiki-latest-categorylinks.sql.gz"), on_link)
        print("[3/4] связи страница-категория собраны", flush=True)
    else:
        print(f"[3/4] {members_path} уже есть", flush=True)

    category_ids: dict[int, str] = {}
    with open(pages_path, "r", encoding="utf-8") as handle:
        for line in handle:
            parts = line.rstrip("\n").split("\t")
            if len(parts) == 3 and parts[1] == "14":
                category_ids[int(parts[0])] = parts[2]
    print(f"[4/4] категорий в дампе: {len(category_ids)}", flush=True)

    title2id, subcategories, _ = build_links(members_path, category_ids)
    seeds = [title2id[name] for name in seed_titles() if name in title2id]
    print(f"[4/4] корней найдено: {len(seeds)} из {len(seed_titles())}", flush=True)

    accepted = walk_tree(seeds, subcategories, category_ids, max_depth)
    print(f"[4/4] категорий в дереве: {len(accepted)}", flush=True)

    score = count_articles(members_path, title2id, accepted)
    print(f"[4/4] статей-кандидатов: {len(score)}", flush=True)

    selection_path = os.path.join(out_dir, "selection.tsv")
    with open(selection_path, "w", encoding="utf-8") as out:
        for pid, value in score.most_common():
            out.write(f"{pid}\t{value}\n")
    print(f"[4/4] записано {len(score)} кандидатов -> {selection_path}", flush=True)


TOPIC_PATTERN = re.compile(
    r"астроном|астрофизик|астрометр|астросфер|звёзд|звезд|планет|галакт|туманн"
    r"|космонавт|космонавтик|космологи|космогони|космическ|спутник|телескоп"
    r"|комет|астероид|метеорит|метеор|обсерватори|созвезд|сверхнов|пульсар"
    r"|квазар|экзопланет|солнечн|лунн|селено|кратер|скоплени|карликов"
    r"|межзвёздн|межпланетн|орбит|ракет|небесн|зодиак|гелиосфер|магнитосфер"
    r"|планетоход|астронавт|шаттл|космодром|мессье|койпера|оорта|реликтов"
    r"|эклиптик|протуберанец|хромосфер|фотосфер|сейферт|блазар|параллакс"
    r"|светимост|спектральн|затмени|покрыти|прохождени|сближени|противостояни"
    r"|элонгаци|азимут|зенит|перигей|апогей|альбедо|болид|радиант|прецесси"
    r"|невесомост|перегрузк|скафандр|стыковк|спускаем|орбитальн|ионосфер",
    re.I,
)
TOKEN_SPLIT = re.compile(r"[^0-9a-zа-яё]+")


def text_metrics(text: str, title: str) -> tuple[int, float]:
    """Возвращает (число тематических токенов, плотность на 1000 токенов)."""
    tokens = [t for t in TOKEN_SPLIT.split((title + " " + text).lower().replace("ё", "е"))
              if len(t) >= 3]
    if not tokens:
        return 0, 0.0
    hits = sum(1 for token in tokens if TOPIC_PATTERN.search(token))
    return hits, 1000.0 * hits / len(tokens)


def filter_jsonl(path: str, selection_path: str, out_dir: str, target: int,
                 min_density: float, min_chars: int) -> None:
    scores: dict[int, int] = {}
    if os.path.exists(selection_path):
        with open(selection_path, "r", encoding="utf-8") as handle:
            for line in handle:
                parts = line.rstrip("\n").split("\t")
                if len(parts) == 2:
                    scores[int(parts[0])] = int(parts[1])

    rows: list[tuple[float, int, dict]] = []
    total = rejected_empty = rejected_density = 0
    with open(path, "r", encoding="utf-8") as handle:
        for line in handle:
            total += 1
            record = json.loads(line)
            text = record.get("text", "")
            if len(text) < min_chars:
                rejected_empty += 1
                continue
            hits, density = text_metrics(text, record.get("title", ""))
            if hits < 3 or density < min_density:
                rejected_density += 1
                continue
            rows.append((density, scores.get(int(record.get("id", 0)), 0), record))

    print(f"прочитано {total}, отброшено по длине {rejected_empty}, "
          f"по теме {rejected_density}, прошло {len(rows)}", flush=True)

    rows.sort(key=lambda item: (-item[1], -item[0]))
    kept = rows[:target]
    print(f"оставлено {len(kept)} (цель {target})", flush=True)

    out_path = os.path.join(out_dir, "documents.jsonl")
    with open(out_path, "w", encoding="utf-8") as out:
        for _, _, record in kept:
            out.write(json.dumps(record, ensure_ascii=False) + "\n")

    hist = Counter(min(int(d), 40) // 2 * 2 for d, _, _ in kept)
    with open(os.path.join(out_dir, "corpus_stats.json"), "w", encoding="utf-8") as out:
        json.dump({"documents": len(kept), "documents_before_filter": total,
                   "rejected_short": rejected_empty, "rejected_offtopic": rejected_density,
                   "min_density_per_1000": min_density,
                   "density_histogram": dict(sorted(hist.items()))},
                  out, ensure_ascii=False, indent=2)
    print(f"записано -> {out_path}", flush=True)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--dump-dir", default="data/dumps")
    parser.add_argument("--out", default="corpus/space")
    parser.add_argument("--max-depth", type=int, default=8)
    parser.add_argument("--filter-jsonl", default="",
                        help="режим второй ступени: отфильтровать готовый JSONL")
    parser.add_argument("--target", type=int, default=36000)
    parser.add_argument("--min-density", type=float, default=2.0,
                        help="минимум тематических токенов на 1000 токенов текста")
    parser.add_argument("--min-chars", type=int, default=1200)
    args = parser.parse_args()

    os.makedirs(args.out, exist_ok=True)
    if args.filter_jsonl:
        filter_jsonl(args.filter_jsonl, os.path.join(args.out, "selection.tsv"), args.out,
                     args.target, args.min_density, args.min_chars)
        return 0
    category_stage(args.dump_dir, args.out, args.max_depth)
    return 0


if __name__ == "__main__":
    sys.exit(main())
