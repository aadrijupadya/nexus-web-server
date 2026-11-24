#ifndef FILE_CRUD_STORE_H
#define FILE_CRUD_STORE_H

#include <mutex>
#include <string>
#include <vector>

#include <boost/filesystem.hpp>
#include <boost/optional.hpp>

#include "crud_store.h"

class FileCrudStore : public CrudStore {
 public:
  explicit FileCrudStore(const std::string& data_path);

  Id Create(const std::string& entity, const std::string& json) override;
  boost::optional<std::string> Read(const std::string& entity,
                                    Id id) const override;
  PutResult Put(const std::string& entity, Id id,
                const std::string& json) override;
  bool Delete(const std::string& entity, Id id) override;
  std::vector<Id> List(const std::string& entity) const override;

 private:
  boost::filesystem::path root_path_;
  mutable std::mutex mutex_;

  std::vector<Id> ListUnlocked(const std::string& entity) const;
  void ValidateEntity(const std::string& entity) const;
  boost::filesystem::path EntityPath(const std::string& entity) const;
  boost::filesystem::path RecordPath(const std::string& entity, Id id) const;
};

#endif  // FILE_CRUD_STORE_H
