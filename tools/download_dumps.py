#!/usr/bin/env python3
"""Устойчивая докачка дампов Википедии с возобновлением.

curl в этой среде падает на обрывах TLS, поэтому качаем сами: Range-запросы,
повторы, проверка размера по Content-Length, лог в файл.

  python3 tools/download_dumps.py --out data/dumps
"""
from __future__ import annotations

import argparse
import os
import sys
import time
import urllib.error
import urllib.request

BASE = "https://dumps.wikimedia.org/ruwiki/latest/"
FILES = [
    "ruwiki-latest-page.sql.gz",
    "ruwiki-latest-linktarget.sql.gz",
    "ruwiki-latest-pages-articles-multistream.xml.bz2",
]
USER_AGENT = "IRLabStudent/1.0 (MAI IR course lab; student@example.invalid)"


def remote_size(url: str, timeout: float) -> int:
    request = urllib.request.Request(url, headers={"User-Agent": USER_AGENT}, method="HEAD")
    with urllib.request.urlopen(request, timeout=timeout) as response:
        return int(response.headers.get("Content-Length", "0"))


def download(name: str, out_dir: str, timeout: float = 60.0) -> bool:
    url = BASE + name
    path = os.path.join(out_dir, name)
    part = path + ".part"
    for attempt in range(200):
        try:
            total = remote_size(url, timeout)
        except (urllib.error.URLError, TimeoutError, OSError):
            print(f"[{name}] HEAD failed, retry {attempt}", flush=True)
            time.sleep(3)
            continue

        have = os.path.getsize(part) if os.path.exists(part) else 0
        if have >= total > 0:
            os.replace(part, path)
            print(f"[{name}] готово {total/1e6:.1f} МБ", flush=True)
            return True

        headers = {"User-Agent": USER_AGENT}
        if have:
            headers["Range"] = f"bytes={have}-"
        try:
            request = urllib.request.Request(url, headers=headers)
            with urllib.request.urlopen(request, timeout=timeout) as response:
                mode = "ab" if have and response.status == 206 else "wb"
                with open(part, mode) as handle:
                    while True:
                        chunk = response.read(1 << 20)
                        if not chunk:
                            break
                        handle.write(chunk)
        except (urllib.error.URLError, TimeoutError, OSError) as error:
            print(f"[{name}] обрыв на {have/1e6:.1f} МБ: {error}", flush=True)
            time.sleep(2)
            continue
        print(f"[{name}] пачка докачана до {os.path.getsize(part)/1e6:.1f}/{total/1e6:.1f} МБ",
              flush=True)
    return False


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--out", default="data/dumps")
    parser.add_argument("--only", nargs="*", default=None)
    args = parser.parse_args()
    os.makedirs(args.out, exist_ok=True)
    targets = args.only or FILES
    for name in targets:
        path = os.path.join(args.out, name)
        if os.path.exists(path) and os.path.getsize(path) > 0:
            print(f"[{name}] уже есть", flush=True)
            continue
        ok = download(name, args.out)
        print(f"[{name}] {'OK' if ok else 'FAIL'}", flush=True)
    print("DONE", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
