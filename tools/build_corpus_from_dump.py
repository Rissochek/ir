#!/usr/bin/env python3
"""Сборка корпуса из дампа Википедии (лаба 01).

Дамп XML содержит все статьи сразу, поэтому ходить в API по каждой странице
не нужно. Схема:

  1) page.sql.gz          -> id -> (namespace, title) для статей (0) и категорий (14)
  2) linktarget.sql.gz    -> link id -> (namespace, title) для целей ссылок
  3) categorylinks.sql.gz -> (cl_from, cl_type, cl_target_id): статья -> категория
  4) multistream XML      -> викитекст статей; берём только отобранные id

Шаги 1-3 дают множество id статей темы, шаг 4 — их текст. Каждый шаг пишет
свой файл в рабочий каталог: повторный запуск не начинает заново.

    python3 tools/build_corpus_from_dump.py --dump-dir data/dumps --out corpus/space \\
        --roots "Астрономия" "Космонавтика" --target 38000
"""
from __future__ import annotations

import argparse
import bz2
import gzip
import html
import json
import os
import re
import sys
import time


RE_PAGE_ROW = re.compile(rb"\((\d+),(\d+),'((?:[^'\\]|\\.)*)'")


def _unescape_sql(text: bytes) -> str:
    """Раскрывает экранирование MySQL в заголовке статьи."""
    replaced = text.replace(rb"\'", b"'").replace(rb"\\\\", b"\\").replace(rb'\"', b'"')
    return replaced.decode("utf-8", "replace")


def read_pages(path: str, on_page, keep_namespaces: tuple[int, ...] = (0, 14)) -> int:
    """Потоковый разбор page.sql.gz без загрузки файла в память."""
    count = 0
    with gzip.open(path, "rb") as handle:
        buffer = b""
        while True:
            chunk = handle.read(1 << 22)
            if not chunk:
                break
            buffer += chunk
            last_newline = buffer.rfind(b"\n")
            if last_newline < 0:
                continue
            count += _scan_page_rows(buffer[:last_newline], on_page, keep_namespaces)
            buffer = buffer[last_newline + 1 :]
        if buffer:
            count += _scan_page_rows(buffer, on_page, keep_namespaces)
    return count


def _scan_page_rows(data: bytes, on_page, keep_namespaces: tuple[int, ...]) -> int:
    count = 0
    for match in RE_PAGE_ROW.finditer(data):
        page_id = int(match.group(1))
        namespace = int(match.group(2))
        if namespace not in keep_namespaces:
            continue
        on_page(page_id, namespace, _unescape_sql(match.group(3)))
        count += 1
    return count


RE_LINKTARGET_ROW = re.compile(rb"\((\d+),(-?\d+),'((?:[^'\\]|\\.)*)'\)")


def read_linktargets(path: str, on_link) -> int:
    count = 0
    with gzip.open(path, "rb") as handle:
        buffer = b""
        while True:
            chunk = handle.read(1 << 22)
            if not chunk:
                break
            buffer += chunk
            last_newline = buffer.rfind(b"\n")
            if last_newline < 0:
                continue
            count += _scan_linktargets(buffer[:last_newline], on_link)
            buffer = buffer[last_newline + 1 :]
        if buffer:
            count += _scan_linktargets(buffer, on_link)
    return count


def _scan_linktargets(data: bytes, on_link) -> int:
    count = 0
    for match in RE_LINKTARGET_ROW.finditer(data):
        on_link(int(match.group(1)), int(match.group(2)), _unescape_sql(match.group(3)))
        count += 1
    return count


RE_CATEGORYLINK = re.compile(
    rb"\((\d+),'(?:[^'\\]|\\.)*','[^']*','(?:[^'\\]|\\.)*','(\w+)',\d+,(\d+)\)"
)


def read_categorylinks(path: str, on_link) -> int:
    count = 0
    with gzip.open(path, "rb") as handle:
        buffer = b""
        while True:
            chunk = handle.read(1 << 22)
            if not chunk:
                break
            buffer += chunk
            last_newline = buffer.rfind(b"\n")
            if last_newline < 0:
                continue
            count += _scan_categorylinks(buffer[:last_newline], on_link)
            buffer = buffer[last_newline + 1 :]
        if buffer:
            count += _scan_categorylinks(buffer, on_link)
    return count


def _scan_categorylinks(data: bytes, on_link) -> int:
    count = 0
    for match in RE_CATEGORYLINK.finditer(data):
        on_link(int(match.group(1)), match.group(2).decode("ascii", "replace"),
                int(match.group(3)))
        count += 1
    return count


RE_COMMENT = re.compile(r"<!--.*?-->", re.S)
RE_REF = re.compile(r"<ref[^>]*/>|<ref[^>]*>.*?</ref>", re.S | re.I)
RE_TABLE = re.compile(r"\{\|.*?\|\}", re.S)
RE_TEMPLATE = re.compile(r"\{\{[^{}]*\}\}")
RE_FILE_LINK = re.compile(r"\[\[(?:Файл|File|Изображение|Image):[^\]]*\]\]", re.I)
RE_CATEGORY_LINK = re.compile(r"\[\[(?:Категория|Category):[^\]]*\]\]", re.I)
RE_WIKILINK = re.compile(r"\[\[([^\]|]+)(?:\|([^\]]*))?\]\]")
RE_EXTLINK = re.compile(r"\[https?://[^\]]*\]")
RE_HEADING = re.compile(r"^={2,}\s*(.*?)\s*={2,}\s*$", re.M)
RE_TAG = re.compile(r"<[^>]+>")
RE_APOSTROPHE = re.compile(r"'{2,}")
RE_SPACES = re.compile(r"[ \t]+")
RE_BLANK_LINES = re.compile(r"\n{2,}")

TEMPLATE_PASSES = 6


def wikitext_to_text(wikitext: str) -> str:
    """Убирает разметку, оставляя связный текст статьи.

    Правила простые и объяснимые: шаблоны, сноски, таблицы и служебные ссылки
    удаляются целиком, [[A|B]] превращается в B, заголовки разделов остаются
    текстом, HTML-теги вырезаются.
    """
    text = RE_COMMENT.sub(" ", wikitext)
    text = RE_REF.sub(" ", text)
    text = RE_TABLE.sub(" ", text)
    for _ in range(TEMPLATE_PASSES):
        updated = RE_TEMPLATE.sub(" ", text)
        if updated == text:
            break
        text = updated
    text = RE_FILE_LINK.sub(" ", text)
    text = RE_CATEGORY_LINK.sub(" ", text)
    text = RE_EXTLINK.sub(" ", text)
    text = RE_WIKILINK.sub(lambda match: match.group(2) or match.group(1), text)
    text = RE_HEADING.sub(lambda match: match.group(1), text)
    text = RE_TAG.sub(" ", text)
    text = RE_APOSTROPHE.sub("", text)
    text = html.unescape(text)
    text = RE_SPACES.sub(" ", text)
    text = RE_BLANK_LINES.sub("\n\n", text)
    return text.strip()


RE_PAGE_BLOCK = re.compile(r"<page>(.*?)</page>", re.S)
RE_XML_ID = re.compile(r"<id>(\d+)</id>")
RE_XML_TITLE = re.compile(r"<title>(.*?)</title>", re.S)
RE_XML_TEXT = re.compile(r"<text[^>]*>(.*?)</text>", re.S)
RE_XML_REDIRECT = re.compile(r"<redirect\b")


def read_multistream(path: str, wanted: set[int], on_article, min_chars: int = 1200) -> int:
    """Один проход по дампу: потоковая распаковка и разбор блоков <page>.

    Блок может разрезаться между порциями bz2, поэтому хвост буфера держим
    до закрывающего тега.
    """
    produced = 0
    buffer = ""
    with bz2.open(path, "rb") as handle:
        while True:
            chunk = handle.read(1 << 22)
            if not chunk:
                break
            buffer += chunk.decode("utf-8", "replace")
            while True:
                match = RE_PAGE_BLOCK.search(buffer)
                if match is None:
                    break
                block = match.group(1)
                buffer = buffer[match.end() :]
                if RE_XML_REDIRECT.search(block):
                    continue
                id_match = RE_XML_ID.search(block)
                if id_match is None or int(id_match.group(1)) not in wanted:
                    continue
                page_id = int(id_match.group(1))
                title_match = RE_XML_TITLE.search(block)
                text_match = RE_XML_TEXT.search(block)
                if title_match is None or text_match is None:
                    continue
                title = html.unescape(title_match.group(1))
                text = wikitext_to_text(html.unescape(text_match.group(1)))
                if len(text) < min_chars:
                    continue
                on_article(page_id, title, text)
                produced += 1
            if len(buffer) > (1 << 22):
                tail = buffer.rfind("<page")
                buffer = buffer[tail:] if tail >= 0 else buffer[-4096:]
    return produced


def read_pages_file(path: str) -> list[tuple[int, int, str]]:
    rows: list[tuple[int, int, str]] = []
    with open(path, "r", encoding="utf-8") as handle:
        for line in handle:
            parts = line.rstrip("\n").split("\t")
            if len(parts) != 3:
                continue
            rows.append((int(parts[0]), int(parts[1]), parts[2]))
    return rows


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--dump-dir", required=True)
    parser.add_argument("--roots", nargs="+", default=["Астрономия", "Космонавтика"],
                        help="корневые категории без префикса")
    parser.add_argument("--out", required=True)
    parser.add_argument("--target", type=int, default=38000,
                        help="сколько статей нужно получить (минимум 30000)")
    parser.add_argument("--min-chars", type=int, default=1200,
                        help="минимальная длина чистого текста статьи")
    parser.add_argument("--force", action="store_true", help="пересчитать шаги заново")
    parser.add_argument("--no-text", action="store_true",
                        help="остановиться после selection.tsv: текст извлекает dump_extract")
    args = parser.parse_args()

    os.makedirs(args.out, exist_ok=True)
    pages_path = os.path.join(args.out, "pages.tsv")
    categories_path = os.path.join(args.out, "categories.tsv")
    members_path = os.path.join(args.out, "members.tsv")
    selection_path = os.path.join(args.out, "selection.tsv")
    corpus_path = os.path.join(args.out, "documents.jsonl")
    stats_path = os.path.join(args.out, "corpus_stats.json")
    started = time.time()

    page_sql = os.path.join(args.dump_dir, "ruwiki-latest-page.sql.gz")
    linktarget_sql = os.path.join(args.dump_dir, "ruwiki-latest-linktarget.sql.gz")
    categorylinks_sql = os.path.join(args.dump_dir, "ruwiki-latest-categorylinks.sql.gz")
    xml_path = os.path.join(args.dump_dir, "ruwiki-latest-pages-articles-multistream.xml.bz2")

    if args.force or not os.path.exists(pages_path):
        print(f"[1/5] читаю {page_sql}", flush=True)
        with open(pages_path, "w", encoding="utf-8") as out:
            total = read_pages(page_sql, lambda pid, ns, title: out.write(f"{pid}\t{ns}\t{title}\n"))
        print(f"[1/5] страниц в пространствах 0 и 14: {total}", flush=True)
    else:
        print(f"[1/5] {pages_path} уже есть", flush=True)

    if args.force or not os.path.exists(categories_path):
        print(f"[2/5] читаю {linktarget_sql}", flush=True)
        with open(categories_path, "w", encoding="utf-8") as out:
            total_links = 0

            def on_link(link_id: int, namespace: int, title: str) -> None:
                nonlocal total_links
                total_links += 1
                if namespace == 14:
                    out.write(f"{link_id}\t{title}\n")

            read_linktargets(linktarget_sql, on_link)
        print(f"[2/5] целей ссылок всего {total_links}", flush=True)
    else:
        print(f"[2/5] {categories_path} уже есть", flush=True)

    if args.force or not os.path.exists(members_path):
        print(f"[3/5] читаю {categorylinks_sql}", flush=True)
        category_titles: dict[int, str] = {}
        with open(categories_path, "r", encoding="utf-8") as handle:
            for line in handle:
                link_id, title = line.rstrip("\n").split("\t", 1)
                category_titles[int(link_id)] = title
        with open(members_path, "w", encoding="utf-8") as out:
            total_rows = 0

            def on_link(page_id: int, link_type: str, target_id: int) -> None:
                nonlocal total_rows
                total_rows += 1
                title = category_titles.get(target_id)
                if title is None:
                    return
                if link_type in ("page", "subcat"):
                    out.write(f"{title}\t{link_type}\t{page_id}\n")

            read_categorylinks(categorylinks_sql, on_link)
        print(f"[3/5] строк categorylinks: {total_rows}", flush=True)
    else:
        print(f"[3/5] {members_path} уже есть", flush=True)

    print("[4/5] обход дерева категорий", flush=True)

    MAINTENANCE_PREFIXES = (
        "Википедия:", "Обсуждение", "Шаблон:", "Портал:", "Проект:", "Справка:",
        "Файл:", "Модуль:", "Инкубатор:", "Архив:", "К переименованию", "К удалению",
        "К объединению", "К разделению", "Статьи без", "Страницы,", "Википедисты",
    )

    def is_maintenance(title: str) -> bool:
        return title.startswith(MAINTENANCE_PREFIXES)

    category_names: dict[int, str] = {}
    with open(pages_path, "r", encoding="utf-8") as handle:
        for line in handle:
            parts = line.rstrip("\n").split("\t")
            if len(parts) != 3 or parts[1] != "14":
                continue
            category_names[int(parts[0])] = parts[2]
    print(f"[4/5] категорий в дампе: {len(category_names)}", flush=True)

    subcategories: dict[str, list[str]] = {}
    with open(members_path, "r", encoding="utf-8") as handle:
        for line in handle:
            parts = line.rstrip("\n").split("\t")
            if len(parts) != 3 or parts[1] != "subcat":
                continue
            parent = parts[0]
            if is_maintenance(parent):
                continue
            child = category_names.get(int(parts[2]))
            if child and not is_maintenance(child):
                subcategories.setdefault(parent, []).append(child)
    print(f"[4/5] рёбер подкатегорий: {sum(len(v) for v in subcategories.values())}", flush=True)

    visited: set[str] = set()
    frontier = list(args.roots)
    depth = 0
    while frontier:
        next_frontier: list[str] = []
        for category in frontier:
            if category in visited:
                continue
            visited.add(category)
            for child in subcategories.get(category, []):
                if child not in visited:
                    next_frontier.append(child)
        frontier = next_frontier
        depth += 1
    print(f"[4/5] категорий в дереве: {len(visited)}, глубина {depth}", flush=True)

    selected: list[int] = []
    selected_set: set[int] = set()
    with open(members_path, "r", encoding="utf-8") as handle:
        for line in handle:
            parts = line.rstrip("\n").split("\t")
            if len(parts) != 3 or parts[1] != "page":
                continue
            if parts[0] not in visited:
                continue
            page_id = int(parts[2])
            if page_id in selected_set:
                continue
            selected_set.add(page_id)
            selected.append(page_id)
            if len(selected) >= args.target * 2:
                break
    print(f"[4/5] статей найдено: {len(selected)}", flush=True)

    wanted_ids = set(selected[: args.target])
    article_titles: dict[int, str] = {}
    with open(pages_path, "r", encoding="utf-8") as handle:
        for line in handle:
            parts = line.rstrip("\n").split("\t")
            if len(parts) != 3 or parts[1] != "0":
                continue
            page_id = int(parts[0])
            if page_id in wanted_ids:
                article_titles[page_id] = parts[2]
                if len(article_titles) == len(wanted_ids):
                    break
    selected = [page_id for page_id in selected if page_id in article_titles][: args.target]
    with open(selection_path, "w", encoding="utf-8") as out:
        for page_id in selected:
            out.write(f"{page_id}\t{article_titles[page_id]}\n")
    print(f"[4/5] отобрано статей: {len(selected)} -> {selection_path}", flush=True)

    if args.no_text:
        print("[5/5] пропущен (--no-text): текст извлекает dump_extract", flush=True)
        return 0
    if args.force or not os.path.exists(corpus_path):
        print(f"[5/5] читаю {xml_path}", flush=True)
        produced = 0
        wanted = set(selected)
        with open(corpus_path, "w", encoding="utf-8") as out:

            def on_article(page_id: int, title: str, text: str) -> None:
                nonlocal produced
                produced += 1
                record = {
                    "id": page_id,
                    "url": "https://ru.wikipedia.org/wiki/" + title.replace(" ", "_"),
                    "title": title,
                    "text": text,
                    "source": "ru.wikipedia.org",
                }
                out.write(json.dumps(record, ensure_ascii=False) + "\n")
                if produced % 5000 == 0:
                    print(f"[5/5] статей {produced}", flush=True)

            read_multistream(xml_path, wanted, on_article, min_chars=args.min_chars)
        print(f"[5/5] статей записано {produced}, отброшено коротких: {len(wanted) - produced}",
              flush=True)
    else:
        print(f"[5/5] {corpus_path} уже есть", flush=True)

    documents = 0
    characters = 0
    words = 0
    with open(corpus_path, "r", encoding="utf-8") as handle:
        for line in handle:
            record = json.loads(line)
            documents += 1
            text = record.get("text", "")
            characters += len(text)
            words += text.count(" ") + 1 if text else 0
    stats = {
        "documents": documents,
        "characters": characters,
        "words": words,
        "average_characters": round(characters / documents, 1) if documents else 0,
        "average_words": round(words / documents, 1) if documents else 0,
        "categories_visited": len(visited),
        "roots": args.roots,
        "seconds": round(time.time() - started, 1),
        "corpus_bytes": os.path.getsize(corpus_path),
    }
    with open(stats_path, "w", encoding="utf-8") as handle:
        json.dump(stats, handle, ensure_ascii=False, indent=2)
    print(f"[итог] {stats}", flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
