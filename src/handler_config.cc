
#include "handler_config.h"
#include "echo_handler.h"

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

        for (const auto& child : stmt->child_block_->statements_) {
            if (child->tokens_.empty() ||
                child->tokens_[0] != "handler") {
                continue;
            }

            if (found_handler || child->tokens_.size() != 2) {
                throw std::runtime_error("Invalid handler directive");
            }

            const std::string& type = child->tokens_[1];

            if (type == "EchoHandler") {
                router->AddRoute(path, std::make_shared<EchoHandler>());
            } else {
                throw std::runtime_error("Unknown handler: " + type);
            }

            found_handler = true;
        }

        if (!found_handler) {
            throw std::runtime_error("Missing handler for " + path);
        }
    }

    return router;
}
