"""Нормализация URL и фильтрация по правилам источника (лаба 02).

Нормализация нужна, чтобы один и тот же документ не попал в базу дважды:
`/wiki/Звезда`, `/wiki/Звезда#История` и `/wiki/Звезда?` — это одна страница.
"""
from __future__ import annotations

import re
from urllib.parse import parse_qsl, urlencode, urljoin, urlsplit, urlunsplit


TRACKING_PARAMS = {
    "utm_source", "utm_medium", "utm_campaign", "utm_term", "utm_content",
    "fbclid", "gclid", "yclid", "ref", "from", "spm",
}


_UNRESERVED = set("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-._~")


def _normalize_percent(text: str) -> str:
    """Приводит %XX к верхнему регистру и раскрывает %XX для unreserved-символов."""
    result = []
    index = 0
    while index < len(text):
        char = text[index]
        if char == "%" and index + 2 < len(text):
            try:
                code = int(text[index + 1 : index + 3], 16)
            except ValueError:
                result.append(char)
                index += 1
                continue
            decoded = chr(code)
            if decoded in _UNRESERVED:
                result.append(decoded)
            else:
                result.append(f"%{code:02X}")
            index += 3
            continue
        result.append(char)
        index += 1
    return "".join(result)


def normalize(url: str, base: str | None = None) -> str | None:
    """Возвращает канонический вид URL или None, если URL непригоден.

    Правила:
      * только http/https (mailto:, javascript:, tel: отбрасываются);
      * хост в нижнем регистре, порт по умолчанию убирается;
      * фрагмент (#...) отбрасывается: он не влияет на содержимое;
      * параметры сортируются, трекинговые выкидываются;
      * пустой путь заменяется на "/";
      * хвостовой слэш у непустого пути сохраняется: /a и /a/ бывают разными
        страницами, и склеивать их — значит терять документы.
    """
    if not url:
        return None
    absolute = urljoin(base, url.strip()) if base else url.strip()
    parts = urlsplit(absolute)
    scheme = parts.scheme.lower()
    if scheme not in ("http", "https"):
        return None
    host = (parts.hostname or "").lower()
    if not host:
        return None
    port = parts.port
    if (scheme == "http" and port == 80) or (scheme == "https" and port == 443):
        port = None
    netloc = host if port is None else f"{host}:{port}"

    path = _normalize_percent(parts.path or "/")
    if not path.startswith("/"):
        path = "/" + path

    query_pairs = [
        (key, value)
        for key, value in parse_qsl(parts.query, keep_blank_values=True)
        if key.lower() not in TRACKING_PARAMS
    ]
    query_pairs.sort()
    query = urlencode(query_pairs, doseq=True)
    return urlunsplit((scheme, netloc, path, query, ""))


class UrlRules:
    """Правила источника: какие URL обкачивать и как глубоко ходить."""

    def __init__(self, source: dict):
        self.allowed_domains = [domain.lower() for domain in source.get("allowed_domains", [])]
        self.url_patterns = [re.compile(pattern) for pattern in source.get("url_patterns", [])]
        self.deny_patterns = [re.compile(pattern) for pattern in source.get("deny_patterns", [])]
        self.max_depth = int(source.get("max_depth", 6))

    def allows_domain(self, url: str) -> bool:
        host = (urlsplit(url).hostname or "").lower()
        if not self.allowed_domains:
            return True
        for domain in self.allowed_domains:
            if host == domain or host.endswith("." + domain):
                return True
        return False

    def allows(self, url: str, depth: int) -> bool:
        if not self.allows_domain(url):
            return False
        if depth > self.max_depth:
            return False
        for pattern in self.deny_patterns:
            if pattern.search(url):
                return False
        if not self.url_patterns:
            return True
        return any(pattern.search(url) for pattern in self.url_patterns)
