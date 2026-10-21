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

// Fixture for testing the tokenizer directly through ParseToken.
class NginxConfigTokenizerTest : public ::testing::Test {
 protected:
  void SetInput(const std::string& text) { input_.str(text); }

  // Reads one token and returns its type; the token text goes in value.
  // ParseToken appends to value, so it is cleared first.
  NginxConfigParser::TokenType NextToken(std::string* value) {
    value->clear();
    return parser_.ParseToken(&input_, value);
  }

  NginxConfigParser parser_;
  std::stringstream input_;
};

TEST_F(NginxConfigTokenizerTest, NormalTokenEndsAtSemicolon) {
  SetInput("listen;");
  std::string value;
  EXPECT_EQ(NextToken(&value), NginxConfigParser::TOKEN_TYPE_NORMAL);
  EXPECT_EQ(value, "listen");
  EXPECT_EQ(NextToken(&value), NginxConfigParser::TOKEN_TYPE_STATEMENT_END);
  EXPECT_EQ(value, ";");
}

TEST_F(NginxConfigTokenizerTest, StartBlockToken) {
  SetInput("{");
  std::string value;
  EXPECT_EQ(NextToken(&value), NginxConfigParser::TOKEN_TYPE_START_BLOCK);
  EXPECT_EQ(value, "{");
}

TEST_F(NginxConfigTokenizerTest, EndBlockToken) {
  SetInput("}");
  std::string value;
  EXPECT_EQ(NextToken(&value), NginxConfigParser::TOKEN_TYPE_END_BLOCK);
  EXPECT_EQ(value, "}");
}

TEST_F(NginxConfigTokenizerTest, CommentTokenRunsToEndOfLine) {
  SetInput("# hello\nfoo;");
  std::string value;
  EXPECT_EQ(NextToken(&value), NginxConfigParser::TOKEN_TYPE_COMMENT);
  EXPECT_EQ(value, "# hello");
  EXPECT_EQ(NextToken(&value), NginxConfigParser::TOKEN_TYPE_NORMAL);
  EXPECT_EQ(value, "foo");
}

TEST_F(NginxConfigTokenizerTest, DoubleQuotedTokenKeepsQuotes) {
  SetInput("\"bar baz\";");
  std::string value;
  EXPECT_EQ(NextToken(&value), NginxConfigParser::TOKEN_TYPE_NORMAL);
  EXPECT_EQ(value, "\"bar baz\"");
  EXPECT_EQ(NextToken(&value), NginxConfigParser::TOKEN_TYPE_STATEMENT_END);
}

TEST_F(NginxConfigTokenizerTest, SingleQuotedTokenKeepsQuotes) {
  SetInput("'bar baz';");
  std::string value;
  EXPECT_EQ(NextToken(&value), NginxConfigParser::TOKEN_TYPE_NORMAL);
  EXPECT_EQ(value, "'bar baz'");
}

TEST_F(NginxConfigTokenizerTest, EscapedQuoteInsideQuotedToken) {
  SetInput("\"a\\\"b\";");
  std::string value;
  EXPECT_EQ(NextToken(&value), NginxConfigParser::TOKEN_TYPE_NORMAL);
  EXPECT_EQ(value, "\"a\\\"b\"");
}

TEST_F(NginxConfigTokenizerTest, UnterminatedQuoteIsError) {
  SetInput("\"bar");
  std::string value;
  EXPECT_EQ(NextToken(&value), NginxConfigParser::TOKEN_TYPE_ERROR);
}

TEST_F(NginxConfigTokenizerTest, QuoteFollowedDirectlyByTextIsError) {
  SetInput("\"bar\"baz;");
  std::string value;
  EXPECT_EQ(NextToken(&value), NginxConfigParser::TOKEN_TYPE_ERROR);
}

TEST_F(NginxConfigTokenizerTest, EmptyInputIsEof) {
  SetInput("");
  std::string value;
  EXPECT_EQ(NextToken(&value), NginxConfigParser::TOKEN_TYPE_EOF);
  EXPECT_EQ(value, "");
}

TEST_F(NginxConfigTokenizerTest, TokenStreamForSimpleBlock) {
  SetInput("server { listen 80; }");
  std::string value;
  EXPECT_EQ(NextToken(&value), NginxConfigParser::TOKEN_TYPE_NORMAL);
  EXPECT_EQ(value, "server");
  EXPECT_EQ(NextToken(&value), NginxConfigParser::TOKEN_TYPE_START_BLOCK);
  EXPECT_EQ(NextToken(&value), NginxConfigParser::TOKEN_TYPE_NORMAL);
  EXPECT_EQ(value, "listen");
  EXPECT_EQ(NextToken(&value), NginxConfigParser::TOKEN_TYPE_NORMAL);
  EXPECT_EQ(value, "80");
  EXPECT_EQ(NextToken(&value), NginxConfigParser::TOKEN_TYPE_STATEMENT_END);
  EXPECT_EQ(NextToken(&value), NginxConfigParser::TOKEN_TYPE_END_BLOCK);
  EXPECT_EQ(NextToken(&value), NginxConfigParser::TOKEN_TYPE_EOF);
}

TEST_F(NginxConfigTokenizerTest, BareTokenAtEndOfInputIsEof) {
  // Documenting current behavior: a token with no delimiter after it comes
  // back as EOF, which is why Parse rejects a missing semicolon.
  SetInput("foo");
  std::string value;
  EXPECT_EQ(NextToken(&value), NginxConfigParser::TOKEN_TYPE_EOF);
  EXPECT_EQ(value, "foo");
}
