#ifndef CRUD_STORE_H
#define CRUD_STORE_H

#include <cstdint>
#include <string>
#include <vector>

#include <boost/optional.hpp>

class CrudStore {
 public:
  using Id = std::uint64_t;
  enum class PutResult { kCreated, kReplaced };

  virtual ~CrudStore() = default;

  virtual Id Create(const std::string& entity, const std::string& json) = 0;
  virtual boost::optional<std::string> Read(const std::string& entity,
                                            Id id) const = 0;
  virtual PutResult Put(const std::string& entity, Id id,
                        const std::string& json) = 0;
  virtual bool Delete(const std::string& entity, Id id) = 0;
  virtual std::vector<Id> List(const std::string& entity) const = 0;
};

#endif  // CRUD_STORE_H
