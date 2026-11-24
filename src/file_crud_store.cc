#include "file_crud_store.h"

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace fs = boost::filesystem;

namespace {

bool ParseId(const std::string& str, CrudStore::Id* out_id) {
  if (str.empty()) {
    return false;
  }
  for (char c : str) {
    if (c < '0' || c > '9') {
      return false;
    }
  }
  errno = 0;
  char* end = nullptr;
  unsigned long long val = std::strtoull(str.c_str(), &end, 10);
  if (errno != 0 || end != str.c_str() + str.size()) {
    return false;
  }
  *out_id = static_cast<CrudStore::Id>(val);
  return true;
}

}  // namespace

FileCrudStore::FileCrudStore(const std::string& data_path)
    : root_path_(data_path) {}

void FileCrudStore::ValidateEntity(const std::string& entity) const {
  if (entity.empty() || entity == "." || entity == "..") {
    throw std::invalid_argument("Invalid entity name: " + entity);
  }
  for (char c : entity) {
    if (c == '/' || c == '\\' || c == '\0') {
      throw std::invalid_argument("Invalid character in entity name: " + entity);
    }
  }
}

fs::path FileCrudStore::EntityPath(const std::string& entity) const {
  ValidateEntity(entity);
  return root_path_ / entity;
}

fs::path FileCrudStore::RecordPath(const std::string& entity, Id id) const {
  return EntityPath(entity) / std::to_string(id);
}

CrudStore::Id FileCrudStore::Create(const std::string& entity,
                                    const std::string& json) {
  std::lock_guard<std::mutex> lock(mutex_);

  std::vector<Id> ids = ListUnlocked(entity);
  Id next_id = 1;
  for (Id existing : ids) {
    if (existing == next_id) {
      ++next_id;
    } else if (existing > next_id) {
      break;
    }
  }

  fs::path entity_dir = EntityPath(entity);
  boost::system::error_code ec;
  fs::create_directories(entity_dir, ec);
  if (ec) {
    throw std::runtime_error("Failed to create entity directory: " +
                             ec.message());
  }

  fs::path record_file = RecordPath(entity, next_id);
  std::ofstream out(record_file.string(), std::ios::binary | std::ios::trunc);
  if (!out.is_open()) {
    throw std::runtime_error("Failed to open file for writing: " +
                             record_file.string());
  }
  out.write(json.data(), json.size());
  out.close();
  if (!out) {
    throw std::runtime_error("Failed to write record data: " +
                             record_file.string());
  }

  return next_id;
}

boost::optional<std::string> FileCrudStore::Read(const std::string& entity,
                                                 Id id) const {
  std::lock_guard<std::mutex> lock(mutex_);

  fs::path record_file = RecordPath(entity, id);
  boost::system::error_code ec;
  if (!fs::exists(record_file, ec) || !fs::is_regular_file(record_file, ec)) {
    return boost::none;
  }

  std::ifstream in(record_file.string(), std::ios::binary);
  if (!in.is_open()) {
    return boost::none;
  }
  std::ostringstream ss;
  ss << in.rdbuf();
  if (in.bad()) {
    return boost::none;
  }
  return ss.str();
}

CrudStore::PutResult FileCrudStore::Put(const std::string& entity, Id id,
                                        const std::string& json) {
  std::lock_guard<std::mutex> lock(mutex_);

  fs::path entity_dir = EntityPath(entity);
  boost::system::error_code ec;
  fs::create_directories(entity_dir, ec);
  if (ec) {
    throw std::runtime_error("Failed to create entity directory: " +
                             ec.message());
  }

  fs::path record_file = RecordPath(entity, id);
  bool already_exists = fs::exists(record_file, ec) &&
                        fs::is_regular_file(record_file, ec);

  std::ofstream out(record_file.string(), std::ios::binary | std::ios::trunc);
  if (!out.is_open()) {
    throw std::runtime_error("Failed to open file for writing: " +
                             record_file.string());
  }
  out.write(json.data(), json.size());
  out.close();
  if (!out) {
    throw std::runtime_error("Failed to write record data: " +
                             record_file.string());
  }

  return already_exists ? PutResult::kReplaced : PutResult::kCreated;
}

bool FileCrudStore::Delete(const std::string& entity, Id id) {
  std::lock_guard<std::mutex> lock(mutex_);

  fs::path record_file = RecordPath(entity, id);
  boost::system::error_code ec;
  if (!fs::exists(record_file, ec) || !fs::is_regular_file(record_file, ec)) {
    return false;
  }
  return fs::remove(record_file, ec) && !ec;
}

std::vector<CrudStore::Id> FileCrudStore::List(
    const std::string& entity) const {
  std::lock_guard<std::mutex> lock(mutex_);
  return ListUnlocked(entity);
}

std::vector<CrudStore::Id> FileCrudStore::ListUnlocked(
    const std::string& entity) const {
  std::vector<Id> ids;
  fs::path entity_dir = EntityPath(entity);
  boost::system::error_code ec;
  if (!fs::exists(entity_dir, ec) || !fs::is_directory(entity_dir, ec)) {
    return ids;
  }

  fs::directory_iterator it(entity_dir, ec);
  fs::directory_iterator end;
  for (; !ec && it != end; it.increment(ec)) {
    if (!fs::is_regular_file(it->status())) {
      continue;
    }
    Id parsed_id = 0;
    if (ParseId(it->path().filename().string(), &parsed_id)) {
      ids.push_back(parsed_id);
    }
  }

  std::sort(ids.begin(), ids.end());
  return ids;
}
