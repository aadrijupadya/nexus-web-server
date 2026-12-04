#include "cache_store.h"

#include <atomic>
#include <thread>
#include <vector>

#include "gtest/gtest.h"

class CacheStoreTest : public ::testing::Test {
 protected:
  const CacheStore::Clock::time_point now_{};

  ResponseSnapshot MakeSnapshot(const std::string& body) {
    ResponseSnapshot snapshot;
    snapshot.response.result(http::status::ok);
    snapshot.response.body() = body;
    snapshot.stored_at = now_;
    snapshot.expires_at = now_ + std::chrono::seconds(10);
    return snapshot;
  }
};

// Basic cache operations

TEST_F(CacheStoreTest, InsertAndLookup) {
  CacheStore store(100, 3, 50);

  EXPECT_FALSE(store.Get("A", now_));
  ASSERT_TRUE(store.Put("A", MakeSnapshot("hello")));

  auto hit = store.Get("A", now_);
  ASSERT_TRUE(hit);
  EXPECT_EQ(hit->response.body(), "hello");
  EXPECT_EQ(store.Size(), 1u);
  EXPECT_EQ(store.Bytes(), 6u);
}

TEST_F(CacheStoreTest, EvictsLeastRecentlyUsed) {
  CacheStore store(100, 3, 50);

  for (const auto* key : {"A", "B", "C"}) {
    ASSERT_TRUE(store.Put(key, MakeSnapshot(key)));
  }

  ASSERT_TRUE(store.Get("A", now_));
  ASSERT_TRUE(store.Put("D", MakeSnapshot("D")));

  EXPECT_FALSE(store.Get("B", now_));
  EXPECT_TRUE(store.Get("A", now_));
  EXPECT_TRUE(store.Get("C", now_));
  EXPECT_TRUE(store.Get("D", now_));
  EXPECT_EQ(store.Size(), 3u);
  EXPECT_EQ(store.Bytes(), 6u);
}

TEST_F(CacheStoreTest, ByteLimitEvictsMultipleEntries) {
  CacheStore store(8, 10, 7);

  ASSERT_TRUE(store.Put("A", MakeSnapshot("aa")));
  ASSERT_TRUE(store.Put("B", MakeSnapshot("bb")));
  ASSERT_TRUE(store.Put("C", MakeSnapshot("1234567")));

  EXPECT_FALSE(store.Get("A", now_));
  EXPECT_FALSE(store.Get("B", now_));
  EXPECT_EQ(store.Size(), 1u);
  EXPECT_EQ(store.Bytes(), 8u);
}

TEST_F(CacheStoreTest, ReplacementAndErase) {
  CacheStore store(100, 3, 50);

  ASSERT_TRUE(store.Put("A", MakeSnapshot("old")));
  ASSERT_TRUE(store.Put("A", MakeSnapshot("new body")));

  EXPECT_EQ(store.Size(), 1u);
  EXPECT_EQ(store.Bytes(), 9u);

  auto hit = store.Get("A", now_);
  ASSERT_TRUE(hit);
  EXPECT_EQ(hit->response.body(), "new body");

  store.Erase("A");
  store.Erase("missing");

  EXPECT_EQ(store.Size(), 0u);
  EXPECT_EQ(store.Bytes(), 0u);
}

TEST_F(CacheStoreTest, AccountsForHeadersAndRejectsOversizedObjects) {
  CacheStore store(100, 3, 10);

  auto snapshot = MakeSnapshot("abc");
  snapshot.response.set("X-Test", "v");

  ASSERT_TRUE(store.Put("A", snapshot));
  EXPECT_EQ(store.Bytes(), 11u);

  EXPECT_FALSE(store.Put("B", MakeSnapshot("12345678901")));
  EXPECT_EQ(store.Size(), 1u);

  CacheStore small(3, 3, 10);
  EXPECT_FALSE(small.Put("A", MakeSnapshot("abc")));
}

TEST_F(CacheStoreTest, DisabledCache) {
  CacheStore store(0, 3, 50);

  EXPECT_FALSE(store.Put("A", MakeSnapshot("a")));
  EXPECT_FALSE(store.Get("A", now_));
  EXPECT_EQ(store.Bytes(), 0u);
}

TEST_F(CacheStoreTest, ExpiryBoundary) {
  CacheStore store(100, 3, 50);

  ASSERT_TRUE(store.Put("A", MakeSnapshot("a")));

  EXPECT_TRUE(store.Get("A", now_ + std::chrono::seconds(9)));
  EXPECT_FALSE(store.Get("A", now_ + std::chrono::seconds(10)));

  EXPECT_EQ(store.Size(), 0u);
  EXPECT_EQ(store.Bytes(), 0u);
}

TEST_F(CacheStoreTest, SnapshotSurvivesEviction) {
  CacheStore store(100, 1, 50);

  ASSERT_TRUE(store.Put("A", MakeSnapshot("old")));

  auto hit = store.Get("A", now_);
  ASSERT_TRUE(hit);

  ASSERT_TRUE(store.Put("B", MakeSnapshot("new")));

  EXPECT_FALSE(store.Get("A", now_));
  EXPECT_EQ(hit->response.body(), "old");
}

TEST_F(CacheStoreTest, RejectedReplacementInvalidatesExistingEntry) {
  CacheStore store(100, 3, 10);

  ASSERT_TRUE(store.Put("A", MakeSnapshot("old")));
  ASSERT_TRUE(store.Get("A", now_));

  EXPECT_FALSE(store.Put("A", MakeSnapshot("12345678901")));

  EXPECT_FALSE(store.Get("A", now_));
  EXPECT_EQ(store.Size(), 0u);
  EXPECT_EQ(store.Bytes(), 0u);
}

// Concurrent fetch ordering

TEST_F(CacheStoreTest, OlderFetchCannotOverwriteNewerCommit) {
  CacheStore store(100, 3, 50);

  auto older = store.BeginFetch("A");
  auto newer = store.BeginFetch("A");

  ASSERT_LT(older, newer);

  ASSERT_TRUE(store.CommitFetch(
      "A", newer, MakeSnapshot("new")));

  EXPECT_FALSE(store.CommitFetch(
      "A", older, MakeSnapshot("old")));

  auto hit = store.Get("A", now_);
  ASSERT_TRUE(hit);
  EXPECT_EQ(hit->response.body(), "new");
  EXPECT_EQ(store.TrackedFetchKeys(), 0u);
}

TEST_F(CacheStoreTest, NewerFetchCanReplaceOlderCommit) {
  CacheStore store(100, 3, 50);

  auto older = store.BeginFetch("A");
  auto newer = store.BeginFetch("A");

  ASSERT_TRUE(store.CommitFetch(
      "A", older, MakeSnapshot("old")));

  ASSERT_TRUE(store.CommitFetch(
      "A", newer, MakeSnapshot("new")));

  auto hit = store.Get("A", now_);
  ASSERT_TRUE(hit);
  EXPECT_EQ(hit->response.body(), "new");
}

TEST_F(CacheStoreTest, FailedNewerFetchDoesNotBlockOlderFetch) {
  CacheStore store(100, 3, 50);

  auto older = store.BeginFetch("A");
  auto newer = store.BeginFetch("A");

  store.CancelFetch("A", newer);

  ASSERT_TRUE(store.CommitFetch(
      "A", older, MakeSnapshot("old")));

  auto hit = store.Get("A", now_);
  ASSERT_TRUE(hit);
  EXPECT_EQ(hit->response.body(), "old");
  EXPECT_EQ(store.TrackedFetchKeys(), 0u);
}

TEST_F(CacheStoreTest, NewerInvalidationBlocksOlderCommit) {
  CacheStore store(100, 3, 50);

  ASSERT_TRUE(store.Put("A", MakeSnapshot("cached")));

  auto older = store.BeginFetch("A");
  auto newer = store.BeginFetch("A");

  ASSERT_TRUE(store.InvalidateFetch("A", newer));

  EXPECT_FALSE(store.CommitFetch(
      "A", older, MakeSnapshot("old")));

  EXPECT_FALSE(store.Get("A", now_));
  EXPECT_EQ(store.TrackedFetchKeys(), 0u);
}

TEST_F(CacheStoreTest, EvictionDoesNotForgetFetchOrdering) {
  CacheStore store(100, 1, 50);

  auto older = store.BeginFetch("A");
  auto newer = store.BeginFetch("A");

  ASSERT_TRUE(store.CommitFetch(
      "A", newer, MakeSnapshot("new")));

  // Evict A while its older fetch is still outstanding.
  ASSERT_TRUE(store.Put("B", MakeSnapshot("other")));
  EXPECT_FALSE(store.Get("A", now_));

  EXPECT_FALSE(store.CommitFetch(
      "A", older, MakeSnapshot("old")));

  EXPECT_FALSE(store.Get("A", now_));
  EXPECT_TRUE(store.Get("B", now_));
  EXPECT_EQ(store.TrackedFetchKeys(), 0u);
}

TEST_F(CacheStoreTest, FetchMetadataCleanedAfterCompletion) {
  CacheStore store(100, 3, 50);

  auto first = store.BeginFetch("A");
  auto second = store.BeginFetch("A");

  EXPECT_EQ(store.TrackedFetchKeys(), 1u);

  store.CancelFetch("A", first);
  EXPECT_EQ(store.TrackedFetchKeys(), 1u);

  store.CancelFetch("A", second);
  EXPECT_EQ(store.TrackedFetchKeys(), 0u);

  // Completed fetches must not leave permanent metadata.
  for (int i = 0; i < 100; ++i) {
    auto key = std::to_string(i);
    auto sequence = store.BeginFetch(key);
    store.CancelFetch(key, sequence);
  }

  EXPECT_EQ(store.TrackedFetchKeys(), 0u);
}

// Multithreaded stress test

TEST_F(CacheStoreTest, ConcurrentFetchesPreserveCacheInvariants) {
  const size_t max_bytes = 80;
  const size_t max_entries = 10;

  CacheStore store(max_bytes, max_entries, 20);

  std::atomic<bool> start{false};
  std::atomic<bool> valid{true};
  std::vector<std::thread> workers;

  for (int i = 0; i < 25; ++i) {
    workers.emplace_back([&, i]() {
      while (!start.load()) {
        std::this_thread::yield();
      }

      for (int j = 0; j < 100; ++j) {
        const std::string key =
            std::to_string((i + j) % 20);

        auto sequence = store.BeginFetch(key);

        std::this_thread::yield();

        if (j % 7 == 0) {
          store.CancelFetch(key, sequence);
        } else if (j % 5 == 0) {
          store.InvalidateFetch(key, sequence);
        } else {
          store.CommitFetch(
              key, sequence, MakeSnapshot("payload"));
        }

        auto hit = store.Get(key, now_);

        if (hit && hit->response.body() != "payload") {
          valid.store(false);
        }

        if (store.Size() > max_entries ||
            store.Bytes() > max_bytes) {
          valid.store(false);
        }
      }
    });
  }

  start.store(true);

  for (auto& worker : workers) {
    worker.join();
  }

  EXPECT_TRUE(valid.load());
  EXPECT_LE(store.Size(), max_entries);
  EXPECT_LE(store.Bytes(), max_bytes);
  EXPECT_EQ(store.TrackedFetchKeys(), 0u);

  // Verify exact accounting after all threads finish.
  size_t expected_bytes = 0;
  size_t expected_entries = 0;

  for (int i = 0; i < 20; ++i) {
    const std::string key = std::to_string(i);
    auto hit = store.Get(key, now_);

    if (hit) {
      expected_bytes += key.size();
      expected_bytes += hit->response.body().size();
      ++expected_entries;
    }
  }

  EXPECT_EQ(store.Bytes(), expected_bytes);
  EXPECT_EQ(store.Size(), expected_entries);
}
TEST_F(CacheStoreTest, CommitFetchCountsEntryEvictionsAndResetsOutput) {
  CacheStore store(100, 1, 50);
  std::size_t evictions = 99;
  ASSERT_TRUE(store.CommitFetch("A", store.BeginFetch("A"),
                                MakeSnapshot("a"), &evictions));
  EXPECT_EQ(evictions, 0u);

  ASSERT_TRUE(store.CommitFetch("B", store.BeginFetch("B"),
                                MakeSnapshot("b"), &evictions));
  EXPECT_EQ(evictions, 1u);
  EXPECT_FALSE(store.Get("A", now_));

  ASSERT_TRUE(store.CommitFetch("B", store.BeginFetch("B"),
                                MakeSnapshot("updated"), &evictions));
  EXPECT_EQ(evictions, 0u);
  evictions = 99;
  EXPECT_FALSE(store.CommitFetch("B", 0, MakeSnapshot("old"), &evictions));
  EXPECT_EQ(evictions, 0u);
}

TEST_F(CacheStoreTest, CommitFetchCountsByteEvictionsAndAcceptsNullOutput) {
  CacheStore store(8, 10, 7);
  ASSERT_TRUE(store.CommitFetch("A", store.BeginFetch("A"),
                                MakeSnapshot("aa"), nullptr));
  ASSERT_TRUE(store.Put("B", MakeSnapshot("bb")));

  std::size_t evictions = 99;
  ASSERT_TRUE(store.CommitFetch("C", store.BeginFetch("C"),
                                MakeSnapshot("1234567"), &evictions));
  EXPECT_EQ(evictions, 2u);
  EXPECT_EQ(store.Size(), 1u);
  EXPECT_EQ(store.Bytes(), 8u);
  EXPECT_TRUE(store.Get("C", now_));

  ASSERT_TRUE(store.CommitFetch("D", store.BeginFetch("D"),
                                MakeSnapshot("d"), nullptr));
  EXPECT_FALSE(store.Get("C", now_));
  EXPECT_TRUE(store.Get("D", now_));
}
