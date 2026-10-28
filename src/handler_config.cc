
#include "handler_config.h"
#include "echo_handler.h"
#include "static_file_handler.h"

#include <memory>
#include <stdexcept>
#include <string>

std::shared_ptr<RequestRouter> BuildRouter(const NginxConfig& config)
{
  auto router = std::make_shared<RequestRouter>();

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
      router->AddRoute(path, std::make_shared<EchoHandler>());
    } else if (handler_type == "StaticFileHandler") {
      if (!found_root || handler_root.empty()) {
        throw std::runtime_error(
            "StaticFileHandler requires a root for " + path);
      }
      router->AddRoute(
          path, std::make_shared<StaticFileHandler>(handler_root, path));
    } else {
      throw std::runtime_error("Unknown handler: " + handler_type);
    }
  }

  return router;
}
