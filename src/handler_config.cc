#include "handler_config.h"
#include "handler_factory.h"

#include <memory>
#include <set>
#include <stdexcept>
#include <string>

namespace {

// Strict parse: digits only, 1-65535. Returns -1 otherwise.
int ParsePortValue(const std::string& text) {
  if (text.empty() || text.size() > 5) return -1;
  int value = 0;
  for (char c : text) {
    if (c < '0' || c > '9') return -1;
    value = value * 10 + (c - '0');
  }
  return (value >= 1 && value <= 65535) ? value : -1;
}

// True if any statement in the block, at any depth, is a "port"
// directive. Only a top-level port is valid, so a nested one rejects
// the whole config.
bool HasNestedPort(const NginxConfig& config) {
  for (const auto& stmt : config.statements_) {
    if (!stmt->tokens_.empty() && stmt->tokens_[0] == "port") return true;
    if (stmt->child_block_ && HasNestedPort(*stmt->child_block_)) {
      return true;
    }
  }
  return false;
}

}  // namespace

PortStatus FindPort(const NginxConfig& config, int* port) {
  bool found = false;
  for (const auto& stmt : config.statements_) {
    if (!stmt->tokens_.empty() && stmt->tokens_[0] == "port") {
      // A port statement must be a plain "port <number>;" directive.
      // The parser accepts "port 8080 { port 9999; }" as a two-token
      // statement with a child block, so reject the block form too.
      if (stmt->tokens_.size() != 2 || stmt->child_block_) {
        return PortStatus::kInvalid;
      }
      int value = ParsePortValue(stmt->tokens_[1]);
      if (value == -1) return PortStatus::kInvalid;
      if (found) return PortStatus::kInvalid;
      found = true;
      *port = value;
      continue;
    }
    if (stmt->child_block_ && HasNestedPort(*stmt->child_block_)) {
      return PortStatus::kInvalid;
    }
  }
  return found ? PortStatus::kOk : PortStatus::kMissing;
}

int GetPort(const NginxConfig& config) {
  int port = -1;
  return FindPort(config, &port) == PortStatus::kOk ? port : -1;
}

bool HasRootLocation(const NginxConfig& config) {
  for (const auto& stmt : config.statements_) {
    if (stmt->tokens_.size() == 2 && stmt->tokens_[0] == "location" &&
        stmt->tokens_[1] == "/") {
      return true;
    }
  }
  return false;
}

std::shared_ptr<RequestRouter> BuildRouter(const NginxConfig& config)
{
  auto router = std::make_shared<RequestRouter>();
  std::set<std::string> seen_paths;

  for (const auto& stmt : config.statements_) {
    if (stmt->tokens_.empty() || stmt->tokens_[0] != "location") {
      continue;
    }

    if (stmt->tokens_.size() != 2 || !stmt->child_block_) {
      throw std::runtime_error("Invalid location block");
    }

    const std::string& path = stmt->tokens_[1];

    if (path.empty() || path[0] != '/') {
      throw std::runtime_error("Location path must start with /");
    }

    // "/static/" and "/static" are the same location; "/" stays as is.
    std::string route_path = path;
    while (route_path.size() > 1 && route_path.back() == '/') {
      route_path.pop_back();
    }

    if (!seen_paths.insert(route_path).second) {
      throw std::runtime_error("Duplicate location " + path);
    }

    // Each location needs exactly one well-formed "handler <type>;"
    // directive. Positional handler arguments, such as a root after
    // the type, are no longer accepted; handler options live in
    // their own named directives. The factory reads those options
    // out of the block and builds the handler.
    std::string handler_type;
    bool found_handler = false;
    for (const auto& child : stmt->child_block_->statements_) {
      if (child->tokens_.empty() || child->tokens_[0] != "handler") {
        continue;
      }
      if (found_handler) {
        throw std::runtime_error("Duplicate handler directive for " + path);
      }
      // A handler directive must be a plain "handler <type>;"
      // statement. A child block such as "handler not_found {}" is
      // not a valid handler option and must be rejected here.
      if (child->tokens_.size() != 2 || child->child_block_) {
        throw std::runtime_error("Malformed handler directive for " + path +
            ": expected \"handler <type>;\"");
      }
      handler_type = child->tokens_[1];
      found_handler = true;
    }

    if (!found_handler) {
      throw std::runtime_error("Missing handler for " + path);
    }

    router->AddRoute(
        route_path,
        CreateHandler(handler_type, route_path, *stmt->child_block_));
  }

  return router;
}
