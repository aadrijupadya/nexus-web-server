#include <cstdio>
#include <fstream>
#include <glob.h>
#include <sstream>
#include <string>
#include <vector>

#include <boost/log/core.hpp>
#include <boost/log/trivial.hpp>
#include <gtest/gtest.h>

#include "logger.h"

// Returns the files matching a glob pattern, e.g. "test_rotation_*.log".
static std::vector<std::string> MatchingFiles(const std::string& pattern)
{
  glob_t results;
  std::vector<std::string> files;
  if (glob(pattern.c_str(), 0, NULL, &results) == 0)
  {
    for (size_t i = 0; i < results.gl_pathc; ++i)
    {
      files.push_back(results.gl_pathv[i]);
    }
  }
  globfree(&results);
  return files;
}

static void RemoveFiles(const std::vector<std::string>& files)
{
  for (size_t i = 0; i < files.size(); ++i)
  {
    std::remove(files[i].c_str());
  }
}

// Verifies the logging setup: a line written through BOOST_LOG_TRIVIAL
// appears in the file sink formatted as
// [timestamp] [thread ID] [severity] message.
TEST(LoggerTest, WritesFormattedLineToFile)
{
  // Each test sets up its own sinks, so tests stay independent.
  boost::log::core::get()->remove_all_sinks();

  const std::string log_file = "logger_test.log";
  std::remove(log_file.c_str());

  InitLogging(log_file);
  BOOST_LOG_TRIVIAL(info) << "Hello logger test";
  boost::log::core::get()->flush();

  std::ifstream in(log_file);
  ASSERT_TRUE(in.good()) << "log file was not created";
  std::stringstream contents;
  contents << in.rdbuf();
  const std::string text = contents.str();

  EXPECT_NE(text.find("Hello logger test"), std::string::npos);
  EXPECT_NE(text.find("[info]"), std::string::npos);
  // Timestamp starts with the year in brackets, e.g. "[2026-10-26 ".
  EXPECT_NE(text.find("[202"), std::string::npos);
  // ThreadID renders as a hex value in brackets, e.g. "[0x00007f...]".
  EXPECT_NE(text.find("[0x"), std::string::npos);

  std::remove(log_file.c_str());
}

// Verifies file rotation: with a 1-byte size limit, a few short lines
// must produce at least two numbered log files instead of overwriting
// the first one.
TEST(LoggerTest, RotatesFileWhenSizeLimitReached)
{
  boost::log::core::get()->remove_all_sinks();

  // %N in the file-name pattern numbers rotated files; the glob pattern
  // below matches them all for counting and cleanup.
  const std::string pattern = "test_rotation_%N.log";
  const std::string glob_pattern = "test_rotation_*.log";
  RemoveFiles(MatchingFiles(glob_pattern));

  InitLogging(pattern, 1);
  BOOST_LOG_TRIVIAL(info) << "first rotation line";
  BOOST_LOG_TRIVIAL(info) << "second rotation line";
  BOOST_LOG_TRIVIAL(info) << "third rotation line";
  boost::log::core::get()->flush();

  const std::vector<std::string> files = MatchingFiles(glob_pattern);
  EXPECT_GE(files.size(), 2u) << "expected rotation to create extra log files";
  for (size_t i = 0; i < files.size(); ++i)
  {
    std::ifstream in(files[i]);
    ASSERT_TRUE(in.good()) << "rotated log file could not be read: " << files[i];
  }

  RemoveFiles(files);
}
