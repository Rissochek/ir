#!/usr/bin/env python3
"""Сбор id статей по дереву категорий Википедии (лаба 01).

Устойчив к обрывам: очередь категорий и найденные страницы сохраняются после
каждой обработанной пачки, повторный запуск продолжает с того же места.

  python3 tools/collect_ids.py --roots "Категория:Астрономия" "Категория:Космонавтика" \\
      --out data/ids_space.json --state /tmp/ids_space_state.json

Результат (--out): {"pages": {"<id>": "<категория>"}, "categories": [...]}
"""
from __future__ import annotations

import argparse
import gzip
import json
import os
import random
import sys
import time
import urllib.error
import urllib.parse
import urllib.request
from concurrent.futures import ThreadPoolExecutor

API = "https://ru.wikipedia.org/w/api.php"
USER_AGENT = (
    "IRLabStudent/1.0 (MAI information-retrieval course lab; "
    "contact: student@example.invalid) python-urllib"
)


def api_request(params: dict, timeout: float, attempts: int = 5) -> dict:
    payload = dict(params)
    payload.setdefault("format", "json")
    payload.setdefault("formatversion", "2")
    url = API + "?" + urllib.parse.urlencode(payload)
    for attempt in range(attempts):
        try:
            request = urllib.request.Request(
                url, headers={"User-Agent": USER_AGENT, "Accept-Encoding": "gzip"}
            )
            with urllib.request.urlopen(request, timeout=timeout) as response:
                raw = response.read()
                if response.headers.get("Content-Encoding") == "gzip":
                    raw = gzip.decompress(raw)
            return json.loads(raw)
        except urllib.error.HTTPError as error:
            if error.code in (429, 500, 502, 503, 504):
                time.sleep(1.2 * (attempt + 1) + random.random())
                continue
            return {}
        except (urllib.error.URLError, TimeoutError, OSError, json.JSONDecodeError):
            time.sleep(1.0 * (attempt + 1) + random.random())
    return {}


def category_members(category: str, timeout: float) -> tuple[list[int], list[str]] | None:
    """Возвращает (id статей, подкатегории) либо None при сетевой неудаче."""
    article_ids: list[int] = []
    subcategories: list[str] = []
    continuation: dict = {}
    while True:
        params = {
            "action": "query",
            "list": "categorymembers",
            "cmtitle": category,
            "cmlimit": "500",
            "cmtype": "subcat|page",
        }
        params.update(continuation)
        data = api_request(params, timeout)
        if not data or "query" not in data:
            return None
        for member in data["query"].get("categorymembers", []):
            if member["ns"] == 14:
                subcategories.append(member["title"])
            elif member["ns"] == 0:
                article_ids.append(member["pageid"])
        if "continue" in data:
            continuation = data["continue"]
        else:
            return article_ids, subcategories


def load_state(path: str, roots: list[str]) -> dict:
    if os.path.exists(path):
        try:
            with open(path, encoding="utf-8") as handle:
                state = json.load(handle)
            state["queue"] = list(state.get("queue", []))
            state["seen"] = set(state.get("seen", []))
            state["pages"] = dict(state.get("pages", {}))
            return state
        except (OSError, json.JSONDecodeError):
            pass
    return {"queue": list(roots), "seen": set(roots), "pages": {}}


def save_state(path: str, state: dict) -> None:
    tmp = path + ".tmp"
    with open(tmp, "w", encoding="utf-8") as handle:
        json.dump(
            {"queue": state["queue"], "seen": sorted(state["seen"]), "pages": state["pages"]},
            handle,
            ensure_ascii=False,
        )
    os.replace(tmp, path)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--roots", nargs="+", required=True)
    parser.add_argument("--out", required=True)
    parser.add_argument("--state", required=True)
    parser.add_argument("--threads", type=int, default=12)
    parser.add_argument("--timeout", type=float, default=20.0)
    parser.add_argument("--chunk", type=int, default=40,
                        help="сколько категорий брать за одну пачку (и как часто сохраняться)")
    args = parser.parse_args()

    state = load_state(args.state, args.roots)
    print(f"старт: очередь {len(state['queue'])}, категорий {len(state['seen'])}, "
          f"статей {len(state['pages'])}", flush=True)

    started = time.time()
    retries = 0
    while state["queue"]:
        chunk = [state["queue"].pop() for _ in range(min(args.chunk, len(state["queue"])))]
        with ThreadPoolExecutor(max_workers=args.threads) as pool:
            results = list(pool.map(lambda c: category_members(c, args.timeout), chunk))
        failed: list[str] = []
        for category, result in zip(chunk, results):
            if result is None:
                failed.append(category)
                continue
            article_ids, subcategories = result
            for page_id in article_ids:
                state["pages"].setdefault(str(page_id), category)
            for sub in subcategories:
                if sub not in state["seen"]:
                    state["seen"].add(sub)
                    state["queue"].append(sub)
        if failed:
            retries += len(failed)
            state["queue"].extend(failed)
        save_state(args.state, state)
        print(
            f"[{time.time() - started:6.0f}s] очередь={len(state['queue'])} "
            f"категорий={len(state['seen'])} статей={len(state['pages'])} "
            f"повторов={retries}",
            flush=True,
        )

    save_state(args.state, state)
    with open(args.out, "w", encoding="utf-8") as handle:
        json.dump(
            {"pages": state["pages"], "categories": sorted(state["seen"])},
            handle,
            ensure_ascii=False,
        )
    print(f"готово: статей {len(state['pages'])}, категорий {len(state['seen'])}, файл {args.out}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
