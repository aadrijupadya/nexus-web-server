#ifndef HTTP_TYPES_H
#define HTTP_TYPES_H

#include <boost/beast/http.hpp>

namespace http = boost::beast::http;

using Request = http::request<http::string_body>;
using Response = http::response<http::string_body>;

#endif