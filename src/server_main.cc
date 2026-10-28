
//
// async_tcp_echo_server.cpp
// ~~~~~~~~~~~~~~~~~~~~~~~~~
// Source: https://www.boost.org/doc/libs/1_66_0/doc/html/boost_asio/example/cpp03/echo/async_tcp_echo_server.cp
// Copyright (c) 2003-2017 Christopher M. Kohlhoff (chris at kohlhoff dot com)
//
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//

#include <cstdlib>
#include <iostream>
#include <exception>
#include <memory>

#include <boost/asio.hpp>
#include "config_parser.h"
#include "server.h"
#include "handler_config.h"
#include "echo_handler.h"

// Find "port N;" at any nesting level. Returns -1 if absent.
static int GetPort(const NginxConfig& config)
{
  for (const auto& stmt : config.statements_)
  {
    if (stmt->tokens_.size() == 2 && stmt->tokens_[0] == "port")
    {
      return std::atoi(stmt->tokens_[1].c_str());
    }
    if (stmt->child_block_)
    {
      int port = GetPort(*stmt->child_block_);
      if (port != -1) return port;
    }
  }
  return -1;
}

int main(int argc, char* argv[])
{
  try
  {
    if (argc != 2)
    {
      std::cerr << "Usage: webserver <config_file>\n";
      return 1;
    }

    NginxConfigParser parser;
    NginxConfig config;
    if (!parser.Parse(argv[1], &config))
    {
      std::cerr << "Failed to parse config file: " << argv[1] << "\n";
      return 1;
    }

    int port = GetPort(config);
    if (port < 1 || port > 65535)
    {
      std::cerr << "Config must set a valid port, e.g. \"port 8080;\"\n";
      return 1;
    }

    // Build request handlers from location blocks.
    auto router = BuildRouter(config);

    // Preserve legacy echo behavior when no locations are configured.
    bool has_locations = false;
    for (const auto& stmt : config.statements_)
    {
      if (!stmt->tokens_.empty() && stmt->tokens_[0] == "location")
      {
        has_locations = true;
        break;
      }
    }

    if (!has_locations)
    {
      router->AddRoute("/", std::make_shared<EchoHandler>());
    }

    boost::asio::io_service io_service;
    server s(io_service, port, router);
    io_service.run();
  }
  catch (std::exception& e)
  {
    std::cerr << "Exception: " << e.what() << "\n";
    return 1;
  }

  return 0;
}
