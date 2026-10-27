#include "logger.h"

#include <iostream>

#include <boost/log/core.hpp>
#include <boost/log/expressions.hpp>
#include <boost/log/sinks/text_file_backend.hpp>
#include <boost/log/support/date_time.hpp>
#include <boost/log/trivial.hpp>
#include <boost/log/utility/setup/common_attributes.hpp>
#include <boost/log/utility/setup/console.hpp>
#include <boost/log/utility/setup/file.hpp>

void InitLogging(const std::string& log_file_pattern,
                 std::size_t rotation_size_bytes)
{
  // Adds the TimeStamp and ThreadID attributes used by the format below.
  boost::log::add_common_attributes();

  // Shared by both sinks: timestamp, thread ID, severity level, message.
  const char* format = "[%TimeStamp%] [%ThreadID%] [%Severity%] %Message%";

  // Console sink: activity is visible while the server runs. auto_flush
  // keeps lines visible as they happen even when stdout is redirected.
  boost::log::add_console_log(
      std::cout,
      boost::log::keywords::format = format,
      boost::log::keywords::auto_flush = true);

  // File sink: a new file starts at midnight, and also when the current
  // file reaches the rotation size. %N in the pattern numbers rotated
  // files so a rotation never overwrites an earlier log, and open_mode
  // append keeps the existing log when the server restarts. auto_flush
  // keeps the file current after each record.
  boost::log::add_file_log(
      boost::log::keywords::file_name = log_file_pattern,
      boost::log::keywords::rotation_size = rotation_size_bytes,
      boost::log::keywords::time_based_rotation =
          boost::log::sinks::file::rotation_at_time_point(0, 0, 0),
      boost::log::keywords::open_mode = std::ios_base::app,
      boost::log::keywords::format = format,
      boost::log::keywords::auto_flush = true);
}
