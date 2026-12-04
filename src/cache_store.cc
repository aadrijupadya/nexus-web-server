#include "cache_store.h"

#include <limits>
#include <stdexcept>
#include <utility>

CacheStore::CacheStore(std::size_t max_bytes, std::size_t max_entries,
                       std::size_t max_object_bytes)
    : max_bytes_(max_bytes),
      max_entries_(max_entries),
      max_object_bytes_(max_object_bytes) {}

CacheStore::Snapshot CacheStore::Get(const std::string& key,
                                     Clock::time_point now) {
  std::lock_guard<std::mutex> lock(mutex_);

  auto entry = entries_.find(key);
  if (entry == entries_.end()) return nullptr;

  if (now >= entry->second.snapshot->expires_at) {
    Remove(entry);
    return nullptr;
  }

  recency_.splice(recency_.begin(), recency_,
                  entry->second.recency);

  return entry->second.snapshot;
}

bool CacheStore::Put(const std::string& key,
                     ResponseSnapshot snapshot) {
  std::lock_guard<std::mutex> lock(mutex_);

  auto state = fetch_states_.find(key);
  if (state != fetch_states_.end()) {
    state->second.latest_committed = next_sequence_;
  }

  return PutLocked(key, std::move(snapshot));
}

bool CacheStore::PutLocked(const std::string& key,
                           ResponseSnapshot snapshot,
                           std::size_t* eviction_count) {
  auto reject = [&]() {
    EraseLocked(key);
    return false;
  };

  // Logical storage budget: key, body, and header names and values.
  // Allocator overhead and snapshots retained by callers are excluded.
  if (max_bytes_ == 0 || max_entries_ == 0 ||
      max_object_bytes_ == 0) {
    return reject();
  }

  std::size_t object_bytes = 0;

  auto account = [&](std::size_t n) {
    if (n > max_object_bytes_ - object_bytes) return false;
    object_bytes += n;
    return true;
  };

  if (!account(snapshot.response.body().size())) {
    return reject();
  }

  for (const auto& field : snapshot.response.base()) {
    if (!account(field.name_string().size()) ||
        !account(field.value().size())) {
      return reject();
    }
  }

  if (object_bytes > max_bytes_ ||
      key.size() > max_bytes_ - object_bytes) {
    return reject();
  }

  const std::size_t bytes = object_bytes + key.size();

  auto stored =
      std::make_shared<const ResponseSnapshot>(std::move(snapshot));

  EraseLocked(key);

  while (entries_.size() >= max_entries_ ||
         bytes > max_bytes_ - bytes_) {
    Remove(entries_.find(recency_.back()));
    if (eviction_count) ++*eviction_count;
  }

  recency_.push_front(key);

  try {
    entries_.emplace(
        key, Entry{std::move(stored), bytes, recency_.begin()});
  } catch (...) {
    recency_.pop_front();
    throw;
  }

  bytes_ += bytes;
  return true;
}

void CacheStore::Remove(Entries::iterator entry) {
  bytes_ -= entry->second.bytes;
  recency_.erase(entry->second.recency);
  entries_.erase(entry);
}

void CacheStore::Erase(const std::string& key) {
  std::lock_guard<std::mutex> lock(mutex_);

  auto state = fetch_states_.find(key);
  if (state != fetch_states_.end()) {
    state->second.latest_committed = next_sequence_;
  }

  EraseLocked(key);
}

void CacheStore::EraseLocked(const std::string& key) {
  auto entry = entries_.find(key);
  if (entry != entries_.end()) Remove(entry);
}

CacheStore::Sequence CacheStore::BeginFetch(
    const std::string& key) {
  std::lock_guard<std::mutex> lock(mutex_);

  if (next_sequence_ == std::numeric_limits<Sequence>::max()) {
    throw std::overflow_error("Cache fetch sequence exhausted");
  }

  const Sequence sequence = ++next_sequence_;

  auto& state = fetch_states_[key];

  try {
    state.active_fetches.insert(sequence);
  } catch (...) {
    if (state.active_fetches.empty()) {
      fetch_states_.erase(key);
    }
    throw;
  }

  return sequence;
}

bool CacheStore::FinishFetchLocked(
    const std::string& key, Sequence sequence, bool commit) {
  auto it = fetch_states_.find(key);

  if (it == fetch_states_.end()) return false;

  auto& state = it->second;

  // Reject unknown or already completed fetches.
  if (state.active_fetches.erase(sequence) == 0) {
    return false;
  }

  const bool accepted =
      commit && sequence > state.latest_committed;

  if (accepted) {
    state.latest_committed = sequence;
  }

  // No outstanding fetches means no older update can arrive.
  if (state.active_fetches.empty()) {
    fetch_states_.erase(it);
  }

  return accepted;
}

bool CacheStore::CommitFetch(
    const std::string& key, Sequence sequence,
    ResponseSnapshot snapshot, std::size_t* eviction_count) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (eviction_count) *eviction_count = 0;

  if (!FinishFetchLocked(key, sequence, true)) {
    return false;
  }

  return PutLocked(key, std::move(snapshot), eviction_count);
}

bool CacheStore::InvalidateFetch(
    const std::string& key, Sequence sequence) {
  std::lock_guard<std::mutex> lock(mutex_);

  if (!FinishFetchLocked(key, sequence, true)) {
    return false;
  }

  EraseLocked(key);
  return true;
}

void CacheStore::CancelFetch(
    const std::string& key, Sequence sequence) {
  std::lock_guard<std::mutex> lock(mutex_);
  FinishFetchLocked(key, sequence, false);
}

std::size_t CacheStore::Size() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return entries_.size();
}

std::size_t CacheStore::Bytes() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return bytes_;
}

std::size_t CacheStore::TrackedFetchKeys() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return fetch_states_.size();
}