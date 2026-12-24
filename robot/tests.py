"""Тесты робота (лаба 02): нормализация URL, разбор ссылок, полный цикл обкачки.

Полный цикл проверяется на локальном сервере и настоящей MongoDB: так тест
ловит именно те ошибки, которые важны на защите — потерю прогресса,
дубликаты, отсутствие перекачки изменившихся документов.

Запуск:
    python3 -m robot.tests
Тесты MongoDB пропускаются, если демон не запущен: остальные проверки
остаются доступными в любой среде.
"""
from __future__ import annotations

import sys
import threading
import time
import unittest

from .crawler import content_hash, extract_links, extract_title
from .normalize import UrlRules, normalize
from .test_server import serve, write_site

MONGO_URI = "mongodb://localhost:27017"
TEST_DB = "ir_robot_unittest"


def mongo_available() -> bool:
    try:
        from pymongo import MongoClient

        client = MongoClient(MONGO_URI, serverSelectionTimeoutMS=800)
        client.admin.command("ping")
        client.close()
        return True
    except Exception:
        return False


class NormalizeTest(unittest.TestCase):
    def test_removes_fragment(self) -> None:
        self.assertEqual(normalize("https://example.org/a#part"), "https://example.org/a")

    def test_lowercases_host(self) -> None:
        self.assertEqual(normalize("https://Example.ORG/Path"), "https://example.org/Path")

    def test_drops_default_port(self) -> None:
        self.assertEqual(normalize("https://example.org:443/a"), "https://example.org/a")
        self.assertEqual(normalize("http://example.org:80/a"), "http://example.org/a")

    def test_keeps_non_default_port(self) -> None:
        self.assertEqual(normalize("http://example.org:8765/a"), "http://example.org:8765/a")

    def test_sorts_query_and_drops_tracking(self) -> None:
        self.assertEqual(
            normalize("https://example.org/a?b=2&a=1&utm_source=x"),
            "https://example.org/a?a=1&b=2",
        )

    def test_resolves_relative(self) -> None:
        self.assertEqual(
            normalize("../star.html", "https://example.org/wiki/planet.html"),
            "https://example.org/star.html",
        )

    def test_rejects_non_http(self) -> None:
        for bad in ("mailto:a@b.c", "javascript:void(0)", "tel:+7000", "ftp://example.org/a"):
            self.assertIsNone(normalize(bad), bad)

    def test_empty_path_becomes_slash(self) -> None:
        self.assertEqual(normalize("https://example.org"), "https://example.org/")

    def test_idempotent(self) -> None:
        url = "HTTPS://Example.ORG/a/b?z=1#x"
        once = normalize(url)
        self.assertEqual(normalize(once), once)


class UrlRulesTest(unittest.TestCase):
    def rules(self, **overrides) -> UrlRules:
        config = {
            "allowed_domains": ["example.org"],
            "url_patterns": [r"^https://example\.org/wiki/"],
            "deny_patterns": [r"Служебная:"],
            "max_depth": 2,
        }
        config.update(overrides)
        return UrlRules(config)

    def test_allows_subdomains(self) -> None:
        rules = self.rules(allowed_domains=["example.org"], url_patterns=[])
        self.assertTrue(rules.allows("https://en.example.org/wiki/A", 0))
        self.assertFalse(rules.allows("https://example.com/wiki/A", 0))

    def test_respects_patterns_and_depth(self) -> None:
        rules = self.rules()
        self.assertTrue(rules.allows("https://example.org/wiki/Звезда", 0))
        self.assertFalse(rules.allows("https://example.org/news/1", 0))
        self.assertFalse(rules.allows("https://example.org/wiki/Служебная:Вход", 0))
        self.assertFalse(rules.allows("https://example.org/wiki/Звезда", 3))


class ExtractTest(unittest.TestCase):
    def test_extracts_links(self) -> None:
        html = """
        <a href="/a">A</a>
        <A HREF='/b'>B</A>
        <a class="x" href=/c>C</a>
        <a href="#frag">Якорь</a>
        <a href="mailto:x@y.z">Почта</a>
        <a href="javascript:void(0)">JS</a>
        """
        links = extract_links(html, "https://example.org/base")
        self.assertEqual(
            links,
            ["https://example.org/a", "https://example.org/b", "https://example.org/c"],
        )

    def test_extracts_title(self) -> None:
        self.assertEqual(extract_title("<html><title> Звезда </title></html>"), "Звезда")
        self.assertEqual(extract_title("<html>нет заголовка</html>"), "")

    def test_content_hash_is_stable(self) -> None:
        self.assertEqual(content_hash("<p>a</p>"), content_hash("<p>a</p>"))
        self.assertNotEqual(content_hash("<p>a</p>"), content_hash("<p>b</p>"))


@unittest.skipUnless(mongo_available(), "MongoDB не запущена")
class StoreTest(unittest.TestCase):
    def setUp(self) -> None:
        from pymongo import MongoClient

        from .store import Store

        client = MongoClient(MONGO_URI)
        client.drop_database(TEST_DB)
        client.close()
        self.store = Store({"uri": MONGO_URI, "name": TEST_DB})

    def tearDown(self) -> None:
        self.store.client.drop_database(TEST_DB)
        self.store.close()

    def test_enqueue_deduplicates(self) -> None:
        added = self.store.enqueue(["https://example.org/a", "https://example.org/a"], "s", 0)
        self.assertEqual(added, 1)
        self.assertEqual(self.store.stats()["pending"], 1)

    def test_claim_marks_in_progress(self) -> None:
        self.store.enqueue(["https://example.org/a"], "s", 0)
        claimed = self.store.claim("s", 10)
        self.assertEqual(len(claimed), 1)
        self.assertEqual(self.store.claim("s", 10), [])
        self.store.finish("https://example.org/a")
        self.assertEqual(self.store.stats()["done"], 1)

    def test_failed_url_is_retried_then_given_up(self) -> None:
        self.store.enqueue(["https://example.org/a"], "s", 0)
        self.store.claim("s", 1)
        self.store.fail("https://example.org/a", "boom", max_attempts=2, delay=0.0)
        self.assertEqual(self.store.stats()["pending"], 1)
        self.store.claim("s", 1)
        self.store.fail("https://example.org/a", "boom", max_attempts=2, delay=0.0)
        self.assertEqual(self.store.stats()["failed"], 1)

    def test_release_stale_returns_abandoned(self) -> None:
        self.store.enqueue(["https://example.org/a"], "s", 0)
        self.store.claim("s", 1)
        released = self.store.release_stale(timeout_seconds=-1)
        self.assertEqual(released, 1)
        self.assertEqual(self.store.stats()["pending"], 1)


@unittest.skipUnless(mongo_available(), "MongoDB не запущена")
class CrawlLoopTest(unittest.TestCase):
    """Полный проход робота по локальному серверу: очередь, обход ссылок, хеш."""

    @classmethod
    def setUpClass(cls) -> None:
        write_site("/tmp/ir_site_test")
        ready = threading.Event()
        cls.server = serve(8799, "/tmp/ir_site_test", ready)
        ready.wait(2.0)
        cls.thread = threading.Thread(target=cls.server.serve_forever, daemon=True)
        cls.thread.start()

    @classmethod
    def tearDownClass(cls) -> None:
        cls.server.shutdown()
        cls.server.server_close()

    def setUp(self) -> None:
        from pymongo import MongoClient

        client = MongoClient(MONGO_URI)
        client.drop_database(TEST_DB)
        client.close()

    def tearDown(self) -> None:
        from pymongo import MongoClient

        client = MongoClient(MONGO_URI)
        client.drop_database(TEST_DB)
        client.close()

    def config(self) -> dict:
        return {
            "db": {"uri": MONGO_URI, "name": TEST_DB},
            "logic": {
                "timeout": 5,
                "workers": 2,
                "max_attempts": 1,
                "retry_delay": 0.0,
                "batch": 4,
                "respect_robots": True,
                "recrawl_interval": 0,
                "stale_after": 60,
                "user_agent": "IRLabStudent-test/1.0",
            },
            "sources": [
                {
                    "name": "local",
                    "crawl_delay": 0.01,
                    "max_depth": 4,
                    "allowed_domains": ["127.0.0.1"],
                    "url_patterns": [r"^http://127\.0\.0\.1:8799/"],
                    "deny_patterns": [r"/private/"],
                    "start_urls": ["http://127.0.0.1:8799/index.html"],
                    "sitemap_urls": ["http://127.0.0.1:8799/sitemap.xml"],
                }
            ],
        }

    def test_full_pass_crawls_and_saves(self) -> None:
        from .crawler import Crawler

        crawler = Crawler(self.config())
        try:
            crawler.run(once=True)
        finally:
            crawler.store.close()
        from pymongo import MongoClient

        client = MongoClient(MONGO_URI)
        database = client[TEST_DB]
        urls = {document["url"] for document in database.documents.find({}, {"url": 1})}
        self.assertIn("http://127.0.0.1:8799/index.html", urls)
        self.assertIn("http://127.0.0.1:8799/star.html", urls)
        self.assertIn("http://127.0.0.1:8799/planet.html", urls)
        self.assertIn("http://127.0.0.1:8799/galaxy.html", urls)
        self.assertIn("http://127.0.0.1:8799/live.html", urls)
        document = database.documents.find_one({"url": "http://127.0.0.1:8799/star.html"})
        self.assertIn("html", document)
        self.assertEqual(document["source"], "local")
        self.assertIsInstance(document["fetched_at"], int)
        client.close()

    def test_unchanged_page_is_not_duplicated(self) -> None:
        from .crawler import Crawler

        for _ in range(2):
            crawler = Crawler(self.config())
            try:
                crawler.run(once=True)
            finally:
                crawler.store.close()
        from pymongo import MongoClient

        client = MongoClient(MONGO_URI)
        count = client[TEST_DB].documents.count_documents({})
        client.close()
        self.assertEqual(count, 5)


if __name__ == "__main__":
    sys.exit(unittest.main())
