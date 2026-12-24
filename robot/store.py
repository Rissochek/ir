"""Хранилище документов для поискового робота (лаба 02).

Фронтьер очереди и сами документы лежат в MongoDB: робота можно убить в любой
момент, а при следующем запуске он продолжит с того же URL. Всё состояние —
в базе, никакого локального файла прогресса, иначе после потери файла
пришлось бы обкачивать корпус заново.

Коллекции:
  frontier  — очередь URL: url, source, depth, status, attempts, next_at, hash
  documents — скачанные документы: url, html, source, fetched_at, hash
"""
from __future__ import annotations

import time

from pymongo import ASCENDING, MongoClient, UpdateOne


STATUS_PENDING = "pending"
STATUS_DONE = "done"
STATUS_FAILED = "failed"


class Store:
    def __init__(self, db_config: dict):
        uri = db_config.get("uri", "mongodb://localhost:27017")
        name = db_config.get("name", "ir_robot")
        self.client = MongoClient(uri, serverSelectionTimeoutMS=5000)
        self.db = self.client[name]
        self.frontier = self.db["frontier"]
        self.documents = self.db["documents"]
        self._ensure_indexes()

    def _ensure_indexes(self) -> None:
        self.frontier.create_index([("url", ASCENDING)], unique=True)
        self.frontier.create_index([("status", ASCENDING), ("next_at", ASCENDING)])
        self.documents.create_index([("url", ASCENDING)], unique=True)
        self.documents.create_index([("source", ASCENDING)])

    def ping(self) -> bool:
        try:
            self.client.admin.command("ping")
            return True
        except Exception:
            return False


    def enqueue(self, urls, source: str, depth: int) -> int:
        """Добавляет URL в очередь. Существующие не трогаем: их состояние важнее."""
        if not urls:
            return 0
        operations = [
            UpdateOne(
                {"url": url},
                {
                    "$setOnInsert": {
                        "url": url,
                        "source": source,
                        "depth": depth,
                        "status": STATUS_PENDING,
                        "attempts": 0,
                        "next_at": 0.0,
                    }
                },
                upsert=True,
            )
            for url in urls
        ]
        result = self.frontier.bulk_write(operations, ordered=False)
        return result.upserted_count

    def claim(self, source: str, limit: int, now: float | None = None) -> list[dict]:
        """Забирает пачку URL из очереди и сразу помечает их как взятые.

        Атомарность: find_one_and_update по одному документу. Можно было бы
        брать пачку одним запросом, но тогда два воркера могли получить одни
        и те же URL; здесь лишний запрос на документ — цена за корректность.
        """
        now = time.time() if now is None else now
        claimed: list[dict] = []
        query = {
            "source": source,
            "status": STATUS_PENDING,
            "next_at": {"$lte": now},
        }
        for _ in range(limit):
            document = self.frontier.find_one_and_update(
                {**query, "status": STATUS_PENDING},
                {"$set": {"status": "in_progress", "claimed_at": now}},
                sort=[("depth", ASCENDING), ("_id", ASCENDING)],
            )
            if document is None:
                break
            claimed.append(document)
        return claimed

    def finish(self, url: str) -> None:
        self.frontier.update_one(
            {"url": url}, {"$set": {"status": STATUS_DONE, "finished_at": time.time()}}
        )

    def fail(self, url: str, error: str, max_attempts: int, delay: float) -> None:
        document = self.frontier.find_one({"url": url})
        attempts = int(document.get("attempts", 0)) + 1 if document else 1
        status = STATUS_FAILED if attempts >= max_attempts else STATUS_PENDING
        self.frontier.update_one(
            {"url": url},
            {
                "$set": {
                    "status": status,
                    "attempts": attempts,
                    "next_at": time.time() + delay,
                    "last_error": error[:300],
                }
            },
        )

    def release_stale(self, timeout_seconds: float) -> int:
        """Возвращает в очередь URL, зависшие в in_progress после падения воркера."""
        deadline = time.time() - timeout_seconds
        result = self.frontier.update_many(
            {"status": "in_progress", "claimed_at": {"$lt": deadline}},
            {"$set": {"status": STATUS_PENDING}},
        )
        return result.modified_count

    def release_in_progress(self) -> int:
        """Сразу возвращает все in_progress: предыдущий процесс уже не работает."""
        result = self.frontier.update_many(
            {"status": "in_progress"},
            {"$set": {"status": STATUS_PENDING}},
        )
        return result.modified_count

    def stats(self) -> dict:
        pipeline = [{"$group": {"_id": "$status", "count": {"$sum": 1}}}]
        counts = {row["_id"]: row["count"] for row in self.frontier.aggregate(pipeline)}
        return {
            "pending": counts.get(STATUS_PENDING, 0),
            "in_progress": counts.get("in_progress", 0),
            "done": counts.get(STATUS_DONE, 0),
            "failed": counts.get(STATUS_FAILED, 0),
            "documents": self.documents.estimated_document_count(),
        }

    def pending_depth(self) -> int | None:
        document = self.frontier.find_one({"status": STATUS_PENDING}, sort=[("depth", ASCENDING)])
        return int(document["depth"]) if document else None


    def get_hash(self, url: str) -> str | None:
        document = self.documents.find_one({"url": url}, {"hash": 1})
        return document.get("hash") if document else None

    def save_document(self, url: str, html: str, source: str, digest: str) -> None:
        """Пишет документ. Повторная запись обновляет html и время обкачки."""
        self.documents.update_one(
            {"url": url},
            {
                "$set": {
                    "url": url,
                    "html": html,
                    "source": source,
                    "fetched_at": int(time.time()),
                    "hash": digest,
                }
            },
            upsert=True,
        )

    def due_for_recrawl(self, source: str, interval_seconds: float, limit: int) -> list[str]:
        """URL, которые пора перекачать: они есть в базе, но устарели."""
        deadline = time.time() - interval_seconds
        cursor = self.frontier.find(
            {"source": source, "status": STATUS_DONE, "finished_at": {"$lt": deadline}},
            {"url": 1},
        ).limit(limit)
        urls = [document["url"] for document in cursor]
        if urls:
            self.frontier.update_many(
                {"url": {"$in": urls}}, {"$set": {"status": STATUS_PENDING, "next_at": 0.0}}
            )
        return urls

    def close(self) -> None:
        self.client.close()
