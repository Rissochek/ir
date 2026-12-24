#!/usr/bin/env python3
"""Вторая чистка корпуса: убирает остаточный шум, прошедший фильтр плотности.

Почему нужна отдельная ступень. Фильтр по плотности астрономической лексики
(select_corpus.py) отсекает чужие темы по тексту статьи, но пропускает статьи,
где астрономические слова действительно часты, а тема всё равно чужая:

  * «25 августа» — статья-дата, где перечислены космические события этого дня;
  * «Чёрная акула (фильм)» — название совпало с вертолётом, а в тексте
    неизбежно есть слова «звёзды» (актёры) и «орбита» (сюжет);
  * «Оскар (кинопремия, 2006)» — фильмы про космос в списке номинантов.

Такие статьи ядовиты для поиска: короткий запрос «чёрная дыра» вытаскивает
их выше содержательных статей, потому что плотность слов у них высокая.

Признаки взяты по заголовку и по доле «чужих» слов в тексте, а не по
категориям: категория у перечисленных статей бывает вполне астрономической.

    python3 tools/clean_corpus.py --in corpus/space/documents.jsonl \
        --out corpus/space/documents_clean.jsonl
"""
from __future__ import annotations

import argparse
import json
import re
import sys
from collections import Counter


RE_TITLE_DATE = re.compile(
    r"^\d{1,2}\s+(января|февраля|марта|апреля|мая|июня|июля|августа|"
    r"сентября|октября|ноября|декабря)$", re.I)
RE_TITLE_YEAR = re.compile(r"^\d{3,4}(\s+год(\s+до\s+н\.\s*э\.)?)?$", re.I)
RE_TITLE_FILM = re.compile(
    r"\((фильм|телефильм|сериал|мультфильм|телесериал|игра|видеоигра|"
    r"компьютерная игра|песня|альбом|книга|роман|повесть)\b", re.I)
RE_TITLE_AWARD = re.compile(r"(премия|кинопремия|орден|медаль|турнир|кубок)", re.I)


RE_FOREIGN_HINT = re.compile(
    r"(чемпионат|турнир|клуб|сборная|футбол|хоккей|олимпиад|"
    r"фильм|режиссёр|актёр|актриса|кинопреми|номинант|"
    r"праздник|день\s+воинской\s+славы)", re.I)


RE_ASTRO_HINT = re.compile(
    r"(астроном|астрофизик|звезд|звёзд|планет|галакт|туманн|космонавт|"
    r"космологи|телескоп|орбит|спутник|комет|астероид|метеор|созвезд|"
    r"сверхнов|пульсар|квазар|экзопланет|солнечн|лунн|ракет|небесн)", re.I)


RE_ASTRO_HINT_CI = re.compile(RE_ASTRO_HINT.pattern, re.I)
RE_FOREIGN_HINT_CI = re.compile(RE_FOREIGN_HINT.pattern, re.I)


def foreign_share(text: str) -> float:
    """Доля абзацев с чужими маркерами среди абзацев с любыми маркерами."""
    foreign = astro = 0
    for line in text.split("\n"):
        if not line.strip():
            continue
        has_foreign = RE_FOREIGN_HINT_CI.search(line) is not None
        has_astro = RE_ASTRO_HINT_CI.search(line) is not None
        if has_foreign:
            foreign += 1
        if has_astro:
            astro += 1
    total = foreign + astro
    return foreign / total if total else 0.0


def reject_reason(title: str, text: str, foreign_limit: float, astro_min: float) -> str:
    stripped = title.strip()
    if RE_TITLE_DATE.match(stripped):
        return "дата"
    if RE_TITLE_YEAR.match(stripped):
        return "год"
    if RE_TITLE_FILM.search(stripped):
        return "фильм"
    if RE_TITLE_AWARD.search(stripped):
        return "награда"
    if len(RE_ASTRO_HINT_CI.findall(text)) < astro_min:
        return "мало темы"
    if foreign_share(text) > foreign_limit:
        return "чужой текст"
    return ""


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--in", dest="input", required=True)
    parser.add_argument("--out", required=True)
    parser.add_argument("--foreign-limit", type=float, default=0.5,
                        help="доля чужих абзацев, выше которой статья отбрасывается")
    parser.add_argument("--astro-min", type=int, default=5,
                        help="минимум тематических слов в тексте")
    args = parser.parse_args()

    reasons: Counter[str] = Counter()
    kept: Counter[str] = Counter()
    total = 0

    with open(args.input, encoding="utf-8") as src, \
            open(args.out, "w", encoding="utf-8") as dst:
        for line in src:
            record = json.loads(line)
            total += 1
            reason = reject_reason(record.get("title", ""), record.get("text", ""),
                                   args.foreign_limit, args.astro_min)
            if reason:
                reasons[reason] += 1
                continue
            kept[record.get("source") or "unknown"] += 1
            dst.write(json.dumps(record, ensure_ascii=False) + "\n")

    after = sum(kept.values())
    print(f"прочитано {total}, оставлено {after}, отброшено {total - after}")
    for reason, count in reasons.most_common():
        print(f"  {reason}: {count}")
    print("источники после чистки:", dict(kept))
    if after < 30000:
        print(f"ВНИМАНИЕ: документов меньше 30000 ({after})", file=sys.stderr)
    return 0


if __name__ == "__main__":
    sys.exit(main())
