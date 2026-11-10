
//
// async_tcp_echo_server.cpp
// ~~~~~~~~~~~~~~~~~~~~~~~~~
// Source: https://www.boost.org/doc/libs/1_66_0/doc/html/boost_asio/example/cpp03/echo/async_tcp_echo_server.cp
// Copyright (c) 2003-2017 Christopher M. Kohlhoff (chris at kohlhoff dot com)
//
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//
#include <csignal>
#include <cstdlib>
#include <iostream>
#include <exception>
#include <memory>

#include <boost/asio.hpp>
#include <boost/log/trivial.hpp>
#include "config_parser.h"
#include "logger.h"
#include "server.h"
#include "handler_config.h"


int main(int argc, char* argv[])
{
  // Logging is initialized before anything else so that config parsing
  // and startup are captured in the log as well as on the console.
  InitLogging();

  try
  {
    if (argc != 2)
    {
      std::cerr << "Usage: webserver <config_file>\n";
      return 1;
    }

    BOOST_LOG_TRIVIAL(info) << "Server starting, config file: " << argv[1];

    NginxConfigParser parser;
    NginxConfig config;
    if (!parser.Parse(argv[1], &config))
    {
      BOOST_LOG_TRIVIAL(error) << "Failed to parse config file: " << argv[1];
      std::cerr << "Failed to parse config file: " << argv[1] << "\n";
      return 1;
    }
    BOOST_LOG_TRIVIAL(info) << "Config file parsed successfully: " << argv[1];

    int port = -1;
    PortStatus port_status = FindPort(config, &port);
    if (port_status != PortStatus::kOk)
    {
      BOOST_LOG_TRIVIAL(error)
          << (port_status == PortStatus::kMissing
                  ? "Config is missing a port"
                  : "Config has a malformed or out-of-range port");
      BOOST_LOG_TRIVIAL(error) << "Config must set a valid port, e.g. \"port 8080;\"";
      std::cerr << "Config must set a valid port, e.g. \"port 8080;\"\n";
      return 1;
    }

    // Startup requires a configured "/" location. Unmatched requests
    // are handled by that route, so the server never installs a
    // fallback handler of its own.
    if (!HasRootLocation(config))
    {
      BOOST_LOG_TRIVIAL(error)
          << "Config must define a location / handler, e.g. "
             "\"location / { handler not_found; }\"";
      std::cerr << "Config must define a location / handler, e.g. "
                   "\"location / { handler not_found; }\"\n";
      return 1;
    }

    // Build the routing table once from the location blocks. Invalid
    // configuration is rejected here, before the server starts
    // listening.
    auto router = BuildRouter(config);

    boost::asio::io_service io_service;

    // Graceful termination: on Ctrl+C (SIGINT) or SIGTERM, log the signal
    // and stop the io_service so main() can exit cleanly.
    boost::asio::signal_set signals(io_service, SIGINT, SIGTERM);
    signals.async_wait(
        [&io_service](const boost::system::error_code& error, int signal_number) {
          if (!error)
          {
            BOOST_LOG_TRIVIAL(info) << "Received signal " << signal_number
                                    << ", shutting down";
            io_service.stop();
          }
        });

    server s(io_service, port, router);
    BOOST_LOG_TRIVIAL(info) << "Server listening on port " << port;
    io_service.run();
    BOOST_LOG_TRIVIAL(info) << "Server stopped";
  }
  catch (std::exception& e)
  {
    BOOST_LOG_TRIVIAL(error) << "Exception: " << e.what();
    std::cerr << "Exception: " << e.what() << "\n";
    return 1;
  }

  return 0;
}
