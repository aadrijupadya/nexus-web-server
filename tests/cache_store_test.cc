#include "cache_store.h"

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