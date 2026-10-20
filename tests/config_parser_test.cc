#include <sstream>
#include <string>

#include "gtest/gtest.h"
#include "config_parser.h"

// Fixture: holds a parser and an output config, and offers helpers to parse
// either a string or a file.
class NginxConfigParserTest : public ::testing::Test {
 protected:
  bool ParseString(const std::string& text) {
    std::stringstream ss(text);
    return parser_.Parse(&ss, &out_config_);
  }

  bool ParseFile(const char* name) {
    return parser_.Parse(name, &out_config_);
  }

  NginxConfigParser parser_;
  NginxConfig out_config_;
};

TEST_F(NginxConfigParserTest, ExampleConfigFile) {
  EXPECT_TRUE(ParseFile("example_config"));
}

TEST_F(NginxConfigParserTest, MissingFileFails) {
  EXPECT_FALSE(ParseFile("no_such_file_here"));
}

TEST_F(NginxConfigParserTest, SimpleStatement) {
  EXPECT_TRUE(ParseString("foo bar;"));
  ASSERT_EQ(out_config_.statements_.size(), 1u);
  EXPECT_EQ(out_config_.statements_[0]->tokens_.size(), 2u);
  EXPECT_EQ(out_config_.statements_[0]->tokens_[0], "foo");
  EXPECT_EQ(out_config_.statements_[0]->tokens_[1], "bar");
}

TEST_F(NginxConfigParserTest, MultipleStatements) {
  EXPECT_TRUE(ParseString("foo bar;\nbaz qux;"));
  EXPECT_EQ(out_config_.statements_.size(), 2u);
}

TEST_F(NginxConfigParserTest, MissingSemicolonFails) {
  EXPECT_FALSE(ParseString("foo bar"));
}

TEST_F(NginxConfigParserTest, EmptyInput) {
  // Documenting current behavior: decide what you think is correct.
  EXPECT_FALSE(ParseString(""));
}

TEST_F(NginxConfigParserTest, NestedBlock) {
  EXPECT_TRUE(ParseString("server { listen 80; }"));
  ASSERT_EQ(out_config_.statements_.size(), 1u);
  ASSERT_NE(out_config_.statements_[0]->child_block_, nullptr);
  EXPECT_EQ(out_config_.statements_[0]->child_block_->statements_.size(), 1u);
}

TEST_F(NginxConfigParserTest, DeeplyNestedBlocks) {
  EXPECT_TRUE(ParseString("a { b { c { d 1; } } }"));
}

TEST_F(NginxConfigParserTest, EmptyBlock) {
  EXPECT_TRUE(ParseString("server { }"));
}

TEST_F(NginxConfigParserTest, ExtraOpenBraceFails) {
  EXPECT_FALSE(ParseString("server { listen 80;"));
}

TEST_F(NginxConfigParserTest, ExtraCloseBraceFails) {
  EXPECT_FALSE(ParseString("server { listen 80; } }"));
}

TEST_F(NginxConfigParserTest, CloseBraceWithoutOpenFails) {
  EXPECT_FALSE(ParseString("}"));
}

TEST_F(NginxConfigParserTest, BlockWithoutNameFails) {
  EXPECT_FALSE(ParseString("{ listen 80; }"));
}

TEST_F(NginxConfigParserTest, CommentLine) {
  EXPECT_TRUE(ParseString("# a comment\nfoo bar;"));
  EXPECT_EQ(out_config_.statements_.size(), 1u);
}

TEST_F(NginxConfigParserTest, TrailingComment) {
  EXPECT_TRUE(ParseString("foo bar; # trailing\n"));
}

TEST_F(NginxConfigParserTest, DoubleQuotedString) {
  EXPECT_TRUE(ParseString("foo \"bar baz\";"));
  ASSERT_EQ(out_config_.statements_.size(), 1u);
  EXPECT_EQ(out_config_.statements_[0]->tokens_.size(), 2u);
}

TEST_F(NginxConfigParserTest, SingleQuotedString) {
  EXPECT_TRUE(ParseString("foo 'bar baz';"));
}

TEST_F(NginxConfigParserTest, QuotedStringContainingSemicolonAndBrace) {
  EXPECT_TRUE(ParseString("foo \"a;b{c}\";"));
  EXPECT_EQ(out_config_.statements_.size(), 1u);
}

TEST_F(NginxConfigParserTest, UnterminatedQuoteFails) {
  EXPECT_FALSE(ParseString("foo \"bar;"));
}

TEST_F(NginxConfigParserTest, QuoteFollowedDirectlyByTokenFails) {
  EXPECT_FALSE(ParseString("foo \"bar\"baz;"));
}

TEST_F(NginxConfigParserTest, EscapedQuoteInString) {
  EXPECT_TRUE(ParseString("foo \"a\\\"b\";"));
}

TEST_F(NginxConfigParserTest, SemicolonOnlyFails) {
  EXPECT_FALSE(ParseString(";"));
}

TEST_F(NginxConfigParserTest, DoubleSemicolonFails) {
  EXPECT_FALSE(ParseString("foo bar;;"));
}

TEST_F(NginxConfigParserTest, SerializesSimpleStatement) {
  ASSERT_TRUE(ParseString("foo bar;"));
  EXPECT_EQ(out_config_.ToString(0), "foo bar;\n");
}

TEST_F(NginxConfigParserTest, SerializesMultipleStatements) {
  ASSERT_TRUE(ParseString("foo bar; baz qux;"));
  EXPECT_EQ(out_config_.ToString(0),
            "foo bar;\nbaz qux;\n");
}

TEST_F(NginxConfigParserTest, SerializesNestedBlocks) {
  ASSERT_TRUE(ParseString("server { listen 80; }"));
  EXPECT_EQ(out_config_.ToString(0),
            "server {\n"
            "  listen 80;\n"
            "}\n");
}

TEST_F(NginxConfigParserTest, SerializesNestedBlocksWithIndentation) {
  ASSERT_TRUE(ParseString("http { server { listen 80; } }"));
  EXPECT_EQ(out_config_.ToString(0),
            "http {\n"
            "  server {\n"
            "    listen 80;\n"
            "  }\n"
            "}\n");
}
