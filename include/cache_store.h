#ifndef CACHE_STORE_H
#define CACHE_STORE_H

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <list>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>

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
  using Sequence = uint64_t;

  CacheStore(size_t max_bytes, size_t max_entries,
             size_t max_object_bytes);

  Snapshot Get(const std::string& key, Clock::time_point now);
  bool Put(const std::string& key, ResponseSnapshot snapshot);
  void Erase(const std::string& key);

  // Each started fetch must be committed, invalidated, or cancelled.
  Sequence BeginFetch(const std::string& key);

  bool CommitFetch(const std::string& key, Sequence sequence,
                   ResponseSnapshot snapshot);

  bool InvalidateFetch(const std::string& key, Sequence sequence);

  void CancelFetch(const std::string& key, Sequence sequence);

  size_t Size() const;
  size_t Bytes() const;
  size_t TrackedFetchKeys() const;

 private:
  struct Entry {
    Snapshot snapshot;
    size_t bytes;
    std::list<std::string>::iterator recency;
  };

  struct FetchState {
    Sequence latest_committed = 0;
    std::unordered_set<Sequence> active_fetches;
  };

  using Entries = std::unordered_map<std::string, Entry>;
  using FetchStates = std::unordered_map<std::string, FetchState>;

  // Caller must hold mutex_ for these helpers.
  void Remove(Entries::iterator entry);
  bool PutLocked(const std::string& key, ResponseSnapshot snapshot);
  void EraseLocked(const std::string& key);
  bool FinishFetchLocked(const std::string& key,
                         Sequence sequence, bool commit);

  const size_t max_bytes_;
  const size_t max_entries_;
  const size_t max_object_bytes_;

  mutable std::mutex mutex_;
  Entries entries_;
  std::list<std::string> recency_;
  size_t bytes_ = 0;

  Sequence next_sequence_ = 0;
  FetchStates fetch_states_;
};

#endif  // CACHE_STORE_H