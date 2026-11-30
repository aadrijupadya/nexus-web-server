#include "cache_store.h"

#include <utility>

CacheStore::CacheStore(size_t max_bytes, size_t max_entries,
                       size_t max_object_bytes)
    : max_bytes_(max_bytes), max_entries_(max_entries),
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
  recency_.splice(recency_.begin(), recency_, entry->second.recency);
  return entry->second.snapshot;
}

bool CacheStore::Put(const std::string& key, ResponseSnapshot snapshot) {
  auto reject = [&]() {
    Erase(key);
    return false;
  };

  // Logical storage budget: key, body, and header names and values.
  // Allocator overhead and snapshots retained by callers are excluded.
  if (max_bytes_ == 0 || max_entries_ == 0 || max_object_bytes_ == 0) {
    return reject();
  }

  size_t object_bytes = 0;
  auto account = [&](size_t n) {
    if (n > max_object_bytes_ - object_bytes) return false;
    object_bytes += n;
    return true;
  };

  if (!account(snapshot.response.body().size())) return reject();

  for (const auto& field : snapshot.response.base()) {
    if (!account(field.name_string().size()) || !account(field.value().size())) {
      return reject();
    }
  }

  if (object_bytes > max_bytes_ || key.size() > max_bytes_ - object_bytes) {
    return reject();
  }

  const size_t bytes = object_bytes + key.size();
  auto stored = std::make_shared<const ResponseSnapshot>(std::move(snapshot));
  std::lock_guard<std::mutex> lock(mutex_);
  auto old = entries_.find(key);
  if (old != entries_.end()) Remove(old);

  while (entries_.size() >= max_entries_ || bytes > max_bytes_ - bytes_) {
    Remove(entries_.find(recency_.back()));
  }

  recency_.push_front(key);
  try {
    entries_.emplace(key, Entry{std::move(stored), bytes, recency_.begin()});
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
  auto entry = entries_.find(key);
  if (entry != entries_.end()) Remove(entry);
}

size_t CacheStore::Size() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return entries_.size();
}

size_t CacheStore::Bytes() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return bytes_;
}