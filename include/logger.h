#ifndef LOGGER_H
#define LOGGER_H

#include <cstddef>
#include <string>

// Initializes Boost.Log with two sinks:
//   - console output, so activity is visible while the server runs
//   - a file sink that rotates at midnight and when the file reaches the
//     rotation size (10 MB by default)
// Every log line includes a timestamp, the current thread ID, a severity
// level, and the message, as required by Assignment 4.
// log_file_pattern is a Boost.Log file-name pattern, e.g.
// "webserver_%Y-%m-%d_%N.log". %N numbers rotated files so a rotation
// never overwrites an earlier log, and files are opened in append mode
// so a server restart keeps the existing log. The default writes one
// log file per day in the server's working directory. rotation_size_bytes
// is exposed mainly so tests can force a rotation with a tiny limit.
void InitLogging(const std::string& log_file_pattern = "webserver_%Y-%m-%d_%N.log",
                 std::size_t rotation_size_bytes = 10 * 1024 * 1024);

#endif
