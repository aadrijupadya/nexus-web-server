#include "handler_factory.h"
#include "caching_proxy_backend.h"

#include "crud_handler.h"
#include "echo_handler.h"
#include "file_crud_store.h"
#include "health_handler.h"
#include "not_found_handler.h"
#include "static_file_handler.h"

#include <stdexcept>
#include <string>

namespace {

// True if the token is empty or only a pair of matching quotes ("" or '').
bool IsBlankToken(const std::string& text) {
  if (text.empty()) return true;
  return text.size() == 2 && (text[0] == '"' || text[0] == '\'') &&
         text[1] == text[0];
}

// The factory only reads handler-specific options out of the location
// block. The "handler <type>;" directive itself is validated by
// BuildRouter, so it is skipped here.
bool IsHandlerDirective(const NginxConfigStatement& stmt) {
  return !stmt.tokens_.empty() && stmt.tokens_[0] == "handler";
}

// Throws unless the block holds no options at all. Used by handlers
// that take no arguments, so a stray directive fails with the location
// that caused it instead of being silently ignored.
void RequireNoOptions(const std::string& handler_type,
                      const std::string& location,
                      const NginxConfig& location_config) {
  for (const auto& stmt : location_config.statements_) {
    if (stmt->tokens_.empty() || IsHandlerDirective(*stmt)) continue;
    throw std::runtime_error("handler \"" + handler_type + "\" for " +
        location + " does not take option \"" + stmt->tokens_[0] + "\"");
  }
}

// Reads the single required "<option> <path>;" directive for a handler.
// Anything else in the block is an unsupported option.
std::string ReadRequiredOption(const std::string& handler_type,
                               const std::string& option,
                               const std::string& location,
                               const NginxConfig& location_config) {
  std::string value;
  bool found = false;
  for (const auto& stmt : location_config.statements_) {
    if (stmt->tokens_.empty() || IsHandlerDirective(*stmt)) continue;
    if (stmt->tokens_[0] != option) {
      throw std::runtime_error("unsupported option \"" + stmt->tokens_[0] +
          "\" for handler \"" + handler_type + "\" at " + location);
    }
    if (found) {
      throw std::runtime_error("duplicate " + option + " for " + location);
    }
    // A child block such as "root ./www {}" is not a valid option.
    if (stmt->tokens_.size() != 2 || stmt->child_block_) {
      throw std::runtime_error("malformed " + option + " directive for " +
          location + ": expected \"" + option + " <path>;\"");
    }
    value = stmt->tokens_[1];
    found = true;
  }
  if (!found || IsBlankToken(value)) {
    throw std::runtime_error("handler \"" + handler_type + "\" for " +
        location + " requires \"" + option + " <path>;\"");
  }
  return value;
}

}  // namespace

std::shared_ptr<RequestHandler> CreateHandler(
    const std::string& handler_type,
    const std::string& location,
    const NginxConfig& location_config) {
  if (handler_type == "caching_proxy") {
    const auto config = ParseCachingProxyConfig(location_config, location);
    return std::make_shared<CachingProxyHandler>(
        location, MakeCachingProxyBackend(config, MakeProxyOriginFetch(config)));
  }
  if (handler_type == "echo") {
    RequireNoOptions(handler_type, location, location_config);
    return std::make_shared<EchoHandler>();
  }
  if (handler_type == "static") {
    std::string root =
        ReadRequiredOption(handler_type, "root", location, location_config);
    // A handler at "/" serves the whole request path, so it gets an
    // empty prefix; otherwise the prefix would become "//" and never
    // match.
    return std::make_shared<StaticFileHandler>(
        root, location == "/" ? "" : location);
  }
  if (handler_type == "crud") {
    std::string data_path = ReadRequiredOption(handler_type, "data_path",
                                               location, location_config);
    return std::make_shared<CrudHandler>(
        std::make_shared<FileCrudStore>(data_path),
        location == "/" ? "" : location);
  }
  if (handler_type == "health") {
    RequireNoOptions(handler_type, location, location_config);
    return std::make_shared<HealthHandler>();
  }
  if (handler_type == "not_found") {
    RequireNoOptions(handler_type, location, location_config);
    return std::make_shared<NotFoundHandler>();
  }
  throw std::runtime_error("Unknown handler \"" + handler_type +
      "\" for " + location);
}
