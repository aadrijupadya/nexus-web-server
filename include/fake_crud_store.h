#ifndef FAKE_CRUD_STORE_H
#define FAKE_CRUD_STORE_H

#include <algorithm>
#include <map>
#include <string>
#include <vector>

#include "crud_store.h"

class FakeCrudStore : public CrudStore {
 public:
  FakeCrudStore() = default;

  Id Create(const std::string& entity, const std::string& json) override {
    auto& entity_records = data_[entity];
    Id next_id = 1;
    for (const auto& pair : entity_records) {
      if (pair.first == next_id) {
        ++next_id;
      } else if (pair.first > next_id) {
        break;
      }
    }
    entity_records[next_id] = json;
    return next_id;
  }

  boost::optional<std::string> Read(const std::string& entity,
                                    Id id) const override {
    auto it = data_.find(entity);
    if (it == data_.end()) {
      return boost::none;
    }
    auto record_it = it->second.find(id);
    if (record_it == it->second.end()) {
      return boost::none;
    }
    return record_it->second;
  }

  PutResult Put(const std::string& entity, Id id,
                const std::string& json) override {
    auto& entity_records = data_[entity];
    auto it = entity_records.find(id);
    if (it != entity_records.end()) {
      it->second = json;
      return PutResult::kReplaced;
    }
    entity_records[id] = json;
    return PutResult::kCreated;
  }

  bool Delete(const std::string& entity, Id id) override {
    auto it = data_.find(entity);
    if (it == data_.end()) {
      return false;
    }
    return it->second.erase(id) > 0;
  }

  std::vector<Id> List(const std::string& entity) const override {
    std::vector<Id> ids;
    auto it = data_.find(entity);
    if (it != data_.end()) {
      for (const auto& pair : it->second) {
        ids.push_back(pair.first);
      }
    }
    std::sort(ids.begin(), ids.end());
    return ids;
  }

 private:
  std::map<std::string, std::map<Id, std::string>> data_;
};

#endif  // FAKE_CRUD_STORE_H
