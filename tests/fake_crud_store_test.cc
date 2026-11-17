#include "fake_crud_store.h"

#include <string>
#include <vector>

#include "gtest/gtest.h"

class FakeCrudStoreTest : public ::testing::Test {
 protected:
  FakeCrudStore store_;
};

TEST_F(FakeCrudStoreTest, BasicOperations) {
  // Create
  CrudStore::Id id1 = store_.Create("items", "{\"item\": 1}");
  CrudStore::Id id2 = store_.Create("items", "{\"item\": 2}");
  EXPECT_EQ(id1, 1u);
  EXPECT_EQ(id2, 2u);

  // Read
  auto read1 = store_.Read("items", id1);
  ASSERT_TRUE(read1.is_initialized());
  EXPECT_EQ(*read1, "{\"item\": 1}");

  EXPECT_FALSE(store_.Read("items", 99).is_initialized());
  EXPECT_FALSE(store_.Read("unknown", 1).is_initialized());

  // Put
  EXPECT_EQ(store_.Put("items", 10, "{\"item\": 10}"),
            CrudStore::PutResult::kCreated);
  EXPECT_EQ(store_.Put("items", 10, "{\"item\": 10_mod}"),
            CrudStore::PutResult::kReplaced);
  EXPECT_EQ(*store_.Read("items", 10), "{\"item\": 10_mod}");

  // List
  std::vector<CrudStore::Id> expected = {1u, 2u, 10u};
  EXPECT_EQ(store_.List("items"), expected);
  EXPECT_TRUE(store_.List("empty").empty());

  // Delete
  EXPECT_TRUE(store_.Delete("items", 1));
  EXPECT_FALSE(store_.Delete("items", 1));
  EXPECT_FALSE(store_.Read("items", 1).is_initialized());

  // Re-create fills gap
  CrudStore::Id id_reused = store_.Create("items", "{\"item\": 1_new}");
  EXPECT_EQ(id_reused, 1u);
}
