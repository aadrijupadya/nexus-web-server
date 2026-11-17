#include "file_crud_store.h"

#include <algorithm>
#include <fstream>
#include <future>
#include <set>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include <boost/filesystem.hpp>
#include "gtest/gtest.h"

namespace fs = boost::filesystem;

class FileCrudStoreTest : public ::testing::Test {
 protected:
  void SetUp() override {
    test_dir_ = fs::temp_directory_path() / fs::unique_path("crud_store_test_%%%%-%%%%-%%%%");
    fs::create_directories(test_dir_);
    store_ = std::make_unique<FileCrudStore>(test_dir_.string());
  }

  void TearDown() override {
    boost::system::error_code ec;
    fs::remove_all(test_dir_, ec);
  }

  fs::path test_dir_;
  std::unique_ptr<FileCrudStore> store_;
};

TEST_F(FileCrudStoreTest, CreateAssignsSequentialIds) {
  CrudStore::Id id1 = store_->Create("users", "{\"name\": \"alice\"}");
  CrudStore::Id id2 = store_->Create("users", "{\"name\": \"bob\"}");
  CrudStore::Id id3 = store_->Create("users", "{\"name\": \"charlie\"}");

  EXPECT_EQ(id1, 1u);
  EXPECT_EQ(id2, 2u);
  EXPECT_EQ(id3, 3u);

  EXPECT_EQ(*store_->Read("users", id1), "{\"name\": \"alice\"}");
  EXPECT_EQ(*store_->Read("users", id2), "{\"name\": \"bob\"}");
  EXPECT_EQ(*store_->Read("users", id3), "{\"name\": \"charlie\"}");
}

TEST_F(FileCrudStoreTest, EntitiesHaveIndependentIdSpaces) {
  CrudStore::Id user_id = store_->Create("users", "{\"type\": \"user\"}");
  CrudStore::Id book_id = store_->Create("books", "{\"type\": \"book\"}");

  EXPECT_EQ(user_id, 1u);
  EXPECT_EQ(book_id, 1u);

  EXPECT_EQ(*store_->Read("users", user_id), "{\"type\": \"user\"}");
  EXPECT_EQ(*store_->Read("books", book_id), "{\"type\": \"book\"}");
}

TEST_F(FileCrudStoreTest, ReadReturnsNoneForNonExistentEntityOrId) {
  EXPECT_FALSE(store_->Read("nonexistent_entity", 1).is_initialized());

  store_->Create("users", "{\"name\": \"alice\"}");
  EXPECT_FALSE(store_->Read("users", 999).is_initialized());
}

TEST_F(FileCrudStoreTest, PutCreatesAndReplacesRecord) {
  // Put to a new ID reports kCreated
  CrudStore::PutResult result1 = store_->Put("items", 42, "{\"v\": 1}");
  EXPECT_EQ(result1, CrudStore::PutResult::kCreated);
  EXPECT_EQ(*store_->Read("items", 42), "{\"v\": 1}");

  // Put to an existing ID reports kReplaced
  CrudStore::PutResult result2 = store_->Put("items", 42, "{\"v\": 2}");
  EXPECT_EQ(result2, CrudStore::PutResult::kReplaced);
  EXPECT_EQ(*store_->Read("items", 42), "{\"v\": 2}");
}

TEST_F(FileCrudStoreTest, DeleteRemovesRecordAndReturnsStatus) {
  CrudStore::Id id = store_->Create("notes", "{\"text\": \"hello\"}");
  EXPECT_TRUE(store_->Read("notes", id).is_initialized());

  EXPECT_TRUE(store_->Delete("notes", id));
  EXPECT_FALSE(store_->Read("notes", id).is_initialized());

  // Second delete returns false
  EXPECT_FALSE(store_->Delete("notes", id));
  // Delete non-existent entity returns false
  EXPECT_FALSE(store_->Delete("unknown", 1));
}

TEST_F(FileCrudStoreTest, ListReturnsSortedNumericIds) {
  EXPECT_TRUE(store_->List("empty_entity").empty());

  store_->Put("numbers", 10, "{}");
  store_->Put("numbers", 2, "{}");
  store_->Put("numbers", 100, "{}");
  store_->Put("numbers", 5, "{}");

  std::vector<CrudStore::Id> expected = {2u, 5u, 10u, 100u};
  EXPECT_EQ(store_->List("numbers"), expected);
}

TEST_F(FileCrudStoreTest, ListIgnoresNonNumericOrDirectoryEntries) {
  fs::path entity_dir = test_dir_ / "mixed";
  fs::create_directories(entity_dir);

  // Write valid file
  std::ofstream( (entity_dir / "1").string() ) << "{}";
  std::ofstream( (entity_dir / "2").string() ) << "{}";
  // Write non-numeric file
  std::ofstream( (entity_dir / "not_an_id").string() ) << "{}";
  std::ofstream( (entity_dir / "12abc").string() ) << "{}";
  // Create a subdirectory
  fs::create_directories(entity_dir / "subdir");

  std::vector<CrudStore::Id> expected = {1u, 2u};
  EXPECT_EQ(store_->List("mixed"), expected);
}

TEST_F(FileCrudStoreTest, CreateFillsLowestAvailableIdAfterDeletion) {
  CrudStore::Id id1 = store_->Create("slots", "{\"slot\": 1}");
  CrudStore::Id id2 = store_->Create("slots", "{\"slot\": 2}");
  CrudStore::Id id3 = store_->Create("slots", "{\"slot\": 3}");

  EXPECT_TRUE(store_->Delete("slots", id2));

  // Next create should fill the gap at ID 2
  CrudStore::Id id_reused = store_->Create("slots", "{\"slot\": 2_reused}");
  EXPECT_EQ(id_reused, 2u);

  // Next create should be 4
  CrudStore::Id id4 = store_->Create("slots", "{\"slot\": 4}");
  EXPECT_EQ(id4, 4u);
}

TEST_F(FileCrudStoreTest, PersistenceSurvivesNewStoreInstance) {
  store_->Create("records", "{\"val\": 1}");
  store_->Put("records", 50, "{\"val\": 50}");

  // Instantiate a brand new FileCrudStore pointing to the exact same directory
  FileCrudStore fresh_store(test_dir_.string());

  auto read1 = fresh_store.Read("records", 1);
  ASSERT_TRUE(read1.is_initialized());
  EXPECT_EQ(*read1, "{\"val\": 1}");

  auto read50 = fresh_store.Read("records", 50);
  ASSERT_TRUE(read50.is_initialized());
  EXPECT_EQ(*read50, "{\"val\": 50}");

  std::vector<CrudStore::Id> expected = {1u, 50u};
  EXPECT_EQ(fresh_store.List("records"), expected);
}

TEST_F(FileCrudStoreTest, RejectsInvalidAndPathTraversalEntities) {
  const std::vector<std::string> invalid_entities = {
      "", "..", ".", "../outside", "foo/bar", "foo\\bar", "/etc", "test/../evil"
  };

  for (const auto& bad_entity : invalid_entities) {
    EXPECT_THROW(store_->Create(bad_entity, "{}"), std::invalid_argument);
    EXPECT_THROW(store_->Read(bad_entity, 1), std::invalid_argument);
    EXPECT_THROW(store_->Put(bad_entity, 1, "{}"), std::invalid_argument);
    EXPECT_THROW(store_->Delete(bad_entity, 1), std::invalid_argument);
    EXPECT_THROW(store_->List(bad_entity), std::invalid_argument);
  }
}

TEST_F(FileCrudStoreTest, ConcurrentCreatesAllocateUniqueIdsWithoutOverwrites) {
  const int kNumThreads = 8;
  const int kCreatesPerThread = 20;
  const int kTotalCreates = kNumThreads * kCreatesPerThread;

  std::vector<std::future<std::vector<CrudStore::Id>>> futures;
  futures.reserve(kNumThreads);

  for (int t = 0; t < kNumThreads; ++t) {
    futures.push_back(std::async(std::launch::async, [this, t, kCreatesPerThread]() {
      std::vector<CrudStore::Id> thread_ids;
      thread_ids.reserve(kCreatesPerThread);
      for (int i = 0; i < kCreatesPerThread; ++i) {
        std::string json = "{\"thread\": " + std::to_string(t) + ", \"i\": " + std::to_string(i) + "}";
        thread_ids.push_back(store_->Create("concurrent", json));
      }
      return thread_ids;
    }));
  }

  std::set<CrudStore::Id> all_ids;
  for (auto& f : futures) {
    std::vector<CrudStore::Id> thread_ids = f.get();
    for (CrudStore::Id id : thread_ids) {
      auto insert_result = all_ids.insert(id);
      EXPECT_TRUE(insert_result.second) << "Duplicate ID allocated: " << id;
    }
  }

  EXPECT_EQ(all_ids.size(), static_cast<size_t>(kTotalCreates));

  // Verify all files exist and list matches
  std::vector<CrudStore::Id> listed_ids = store_->List("concurrent");
  EXPECT_EQ(listed_ids.size(), static_cast<size_t>(kTotalCreates));

  for (CrudStore::Id expected_id = 1; expected_id <= static_cast<CrudStore::Id>(kTotalCreates); ++expected_id) {
    EXPECT_TRUE(store_->Read("concurrent", expected_id).is_initialized());
  }
}
