#ifndef CACHE_STORE_H
#define CACHE_STORE_H

#include <chrono>
#include <cstddef>
#include <list>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>

#include "http_types.h"

struct ResponseSnapshot {
  Response response;
  std::chrono::steady_clock::time_point stored_at;
  std::chrono::steady_clock::time_point expires_at;
  std::chrono::seconds initial_age{0};
};

class CacheStore {
 public:
  using Clock = std::chrono::steady_clock;
  using Snapshot = std::shared_ptr<const ResponseSnapshot>;

  CacheStore(size_t max_bytes, size_t max_entries, size_t max_object_bytes);
  Snapshot Get(const std::string& key, Clock::time_point now);
  bool Put(const std::string& key, ResponseSnapshot snapshot);
  void Erase(const std::string& key);
  size_t Size() const;
  size_t Bytes() const;

 private:
  struct Entry {
    Snapshot snapshot;
    size_t bytes;
    std::list<std::string>::iterator recency;
  };
  using Entries = std::unordered_map<std::string, Entry>;
  // Caller must hold mutex_.
  void Remove(Entries::iterator entry);

  const size_t max_bytes_;
  const size_t max_entries_;
  const size_t max_object_bytes_;
  mutable std::mutex mutex_;
  Entries entries_;
  std::list<std::string> recency_;  // Most recently used first.
  size_t bytes_ = 0;
};

#endif  // CACHE_STORE_H
