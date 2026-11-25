#ifndef CRUD_HANDLER_H
#define CRUD_HANDLER_H

#include "crud_store.h"
#include "request_handler.h"

#include <memory>
#include <string>

// Stores JSON documents by entity name and numeric ID.
//
//   POST   <prefix>/<entity>       201 {"id": N}, N is the next free ID
//   GET    <prefix>/<entity>       200 [N, ...], [] for an unknown entity
//   GET    <prefix>/<entity>/<id>  200 stored JSON, 404 if missing
//   PUT    <prefix>/<entity>/<id>  201 if created, 200 if replaced; {"id": N}
//   DELETE <prefix>/<entity>/<id>  204, 404 if missing
//
// Path segments are percent-decoded once, so /Running%20Shoes is the
// entity "Running Shoes".
//
// Errors are JSON {"error": "..."}: 400 for a body that is not valid JSON,
// an ID that is not a positive integer, a malformed %XX escape, or a path
// that is not exactly /<entity> or /<entity>/<id>; 405 with an Allow header for any other
// method; 500 if the store fails.
class CrudHandler : public RequestHandler {
 public:
  CrudHandler(std::shared_ptr<CrudStore> store, const std::string& url_prefix);

  Response handle_request(const Request& request) override;

  std::string HandlerName(const Request&) const override {
    return "CrudHandler";
  }

 private:
  std::shared_ptr<CrudStore> store_;
  std::string url_prefix_;
};

#endif
