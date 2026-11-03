
#include "handler_config.h"
#include "echo_handler.h"
#include "static_file_handler.h"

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

// True if the token is empty or only a pair of matching quotes ("" or '').
bool IsBlankToken(const std::string& text) {
  if (text.empty()) return true;
  return text.size() == 2 && (text[0] == '"' || text[0] == '\'') &&
         text[1] == text[0];
}

}  // namespace

PortStatus FindPort(const NginxConfig& config, int* port) {
  for (const auto& stmt : config.statements_) {
    if (!stmt->tokens_.empty() && stmt->tokens_[0] == "port") {
      if (stmt->tokens_.size() != 2) return PortStatus::kInvalid;
      int value = ParsePortValue(stmt->tokens_[1]);
      if (value == -1) return PortStatus::kInvalid;
      *port = value;
      return PortStatus::kOk;
    }
    if (stmt->child_block_) {
      PortStatus status = FindPort(*stmt->child_block_, port);
      if (status != PortStatus::kMissing) return status;
    }
  }
  return PortStatus::kMissing;
}

int GetPort(const NginxConfig& config) {
  int port = -1;
  return FindPort(config, &port) == PortStatus::kOk ? port : -1;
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

    bool found_handler = false;
    std::string handler_type;
    std::string handler_root;
    bool found_root = false;

    for (const auto& child : stmt->child_block_->statements_) {
      if (child->tokens_.empty()) {
        continue;
      }

      if (child->tokens_[0] == "handler") {
        if (found_handler || child->tokens_.size() < 2 ||
            child->tokens_.size() > 3) {
          throw std::runtime_error("Invalid handler directive");
        }

        handler_type = child->tokens_[1];

        // Also accept the root inline, as in:
        //   handler StaticFileHandler /path/to/root;
        if (child->tokens_.size() == 3) {
          if (found_root) {
            throw std::runtime_error("Duplicate root for " + path);
          }
          handler_root = child->tokens_[2];
          found_root = true;
        }

        found_handler = true;
        continue;
      }

      if (child->tokens_[0] == "root") {
        if (found_root || child->tokens_.size() != 2) {
          throw std::runtime_error("Invalid root directive");
        }

        handler_root = child->tokens_[1];
        found_root = true;
        continue;
      }
    }

    if (!found_handler) {
      throw std::runtime_error("Missing handler for " + path);
    }

    if (handler_type == "EchoHandler") {
      if (found_root) {
        throw std::runtime_error(
            "EchoHandler does not take a root for " + path);
      }
      router->AddRoute(route_path, std::make_shared<EchoHandler>());
    } else if (handler_type == "StaticFileHandler") {
      if (!found_root || IsBlankToken(handler_root)) {
        throw std::runtime_error(
            "StaticFileHandler requires a root for " + path);
      }
      // A handler at "/" serves the whole request path, so it gets an
      // empty prefix; otherwise "//" would never match.
      router->AddRoute(
          route_path,
          std::make_shared<StaticFileHandler>(
              handler_root, route_path == "/" ? "" : route_path));
    } else {
      throw std::runtime_error("Unknown handler: " + handler_type);
    }
  }

  return router;
}