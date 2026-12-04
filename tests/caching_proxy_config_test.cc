#include "caching_proxy_config.h"

#include <gtest/gtest.h>

#include <limits>
#include <sstream>
#include <stdexcept>

namespace {

const char kOptions[] =
    "handler caching_proxy; upstream_host proxy-origin; upstream_port 8081; "
    "upstream_timeout_ms 250; max_response_bytes 1024; max_inflight 25; "
    "cache_max_bytes 4096; cache_max_entries 10; cache_max_object_bytes 512;";

CachingProxyConfig Parse(const std::string& text) {
  NginxConfig config;
  NginxConfigParser parser;
  std::istringstream input(text);
  EXPECT_TRUE(parser.Parse(&input, &config));
  return ParseCachingProxyConfig(config, "/proxy");
}

TEST(CachingProxyConfigTest, ReadsNamedOptionsAndAllowsDisabledCache) {
  auto options = Parse(kOptions);
  EXPECT_EQ(options.upstream_host, "proxy-origin");
  EXPECT_EQ(options.upstream_port, 8081u);
  EXPECT_EQ(options.upstream_timeout.count(), 250);
  EXPECT_EQ(options.max_response_bytes, 1024u);
  EXPECT_EQ(options.max_inflight, 25u);
  EXPECT_EQ(options.cache_max_bytes, 4096u);
  EXPECT_EQ(options.cache_max_entries, 10u);
  EXPECT_EQ(options.cache_max_object_bytes, 512u);
  std::string disabled(kOptions);
  disabled.replace(disabled.find("4096"), 4, "0");
  EXPECT_EQ(Parse(disabled).cache_max_bytes, 0u);
}

TEST(CachingProxyConfigTest, RejectsInvalidLimitsAndOrigin) {
  for (const auto& replacement :
       {std::make_pair("8081", "65536"), std::make_pair("250", "-1"),
        std::make_pair("25", "0"), std::make_pair("512", "2048"),
        std::make_pair("4096", "511"),
        std::make_pair("proxy-origin", "origin/path")}) {
    std::string invalid(kOptions);
    const std::string from(replacement.first);
    invalid.replace(invalid.find(from), from.size(), replacement.second);
    EXPECT_THROW(Parse(invalid), std::runtime_error) << invalid;
  }
}

TEST(CachingProxyConfigTest, RejectsCapacityAboveSizeTMax) {
  const auto max_bytes = std::numeric_limits<std::size_t>::max();
  const auto max_text = std::to_string(max_bytes);
  std::string config(kOptions);
  const auto capacity_pos = config.find("4096");

  config.replace(capacity_pos, 4, max_text);
  EXPECT_EQ(Parse(config).cache_max_bytes, max_bytes);

  config.insert(capacity_pos + max_text.size(), "0");
  EXPECT_THROW(Parse(config), std::runtime_error);
}

TEST(CachingProxyConfigTest, RejectsDuplicateMissingAndUnknownOptions) {
  EXPECT_THROW(Parse(std::string(kOptions) + "upstream_port 80;"),
               std::runtime_error);
  EXPECT_THROW(Parse(std::string(kOptions) + "typo 80;"), std::runtime_error);
  EXPECT_THROW(Parse("handler caching_proxy; upstream_host origin;"),
               std::runtime_error);
}

}  // namespace
