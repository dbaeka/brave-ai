// Copyright (c) 2026 The Brave Authors. All rights reserved.
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this file,
// You can obtain one at https://mozilla.org/MPL/2.0/.

#include "brave/browser/ai_chat/external_agent_bridge/bridge_protocol.h"

#include "testing/gtest/include/gtest/gtest.h"

namespace ai_chat::external_agent_bridge {
namespace {
TEST(BridgeProtocolTest, ParsesValidRequest) {
  Request request{};
  ProtocolError error{};
  EXPECT_TRUE(ParseRequest(R"({"id":7,"method":"hello","params":{}})", &request,
                           &error));
  EXPECT_EQ(request.id, 7);
  EXPECT_EQ(request.method, "hello");
}
TEST(BridgeProtocolTest, RejectsMalformedOversizeAndBadTypes) {
  Request request{};
  ProtocolError error{};
  EXPECT_FALSE(ParseRequest("{", &request, &error));
  EXPECT_FALSE(
      ParseRequest(std::string(kMaxLineLength + 1, ' '), &request, &error));
  EXPECT_FALSE(
      ParseRequest(R"({"id":"x","method":"x","params":{}})", &request, &error));
  EXPECT_FALSE(
      ParseRequest(R"({"id":1,"method":"x","params":[]})", &request, &error));
}
TEST(BridgeProtocolTest, RejectsUnknownMethod) {
  Request request{};
  ProtocolError error{};
  EXPECT_FALSE(ParseRequest(R"({"id":1,"method":"debug","params":{}})",
                            &request, &error));
  EXPECT_EQ(error.code, ErrorCode::kUnknownMethod);
}
TEST(BridgeProtocolTest, ValidatesNamesOriginsAndSessionIds) {
  EXPECT_TRUE(IsValidClientName("claude-code 1"));
  EXPECT_FALSE(IsValidClientName("bad/name"));
  EXPECT_TRUE(IsValidTaskName("task"));
  EXPECT_FALSE(IsValidTaskName(""));
  EXPECT_FALSE(IsValidTaskName(std::string(257, 'x')));
  EXPECT_TRUE(IsValidOrigin("https://example.com"));
  EXPECT_FALSE(IsValidOrigin("file:///tmp"));
  EXPECT_FALSE(IsValidOrigin("https://example.com/path"));
  EXPECT_FALSE(IsValidOrigin("https://user@example.com"));
  EXPECT_TRUE(IsValidSessionId(std::string(32, 'a')));
  EXPECT_FALSE(IsValidSessionId(std::string(31, 'a')));
}
TEST(BridgeProtocolTest, DisplayTextRejectsAnythingThatCanHideOrReorderText) {
  EXPECT_TRUE(IsSafeDisplayText(u"Compare flight prices"));
  EXPECT_TRUE(IsSafeDisplayText(u"Café – 東京 😀"));
  // Bidi override and isolates, zero-width characters, a soft hyphen and the
  // byte-order mark can all disguise text.
  for (char16_t c : {u'\u202E', u'\u202A', u'\u2066', u'\u200E', u'\u200B',
                     u'\u200D', u'\u00AD', u'\uFEFF', u'\u2060'}) {
    EXPECT_FALSE(IsSafeDisplayText(std::u16string(u"ab") + c + u"cd"))
        << static_cast<int>(c);
  }
  // Controls and line breaks, private use, and a lone surrogate.
  for (char16_t c : {u'\0', u'\n', u'\r', u'\t', u'\u0085', u'\u2028',
                     u'\u2029', u'\uE000', char16_t{0xD800}}) {
    EXPECT_FALSE(IsSafeDisplayText(std::u16string(u"ab") + c + u"cd"))
        << static_cast<int>(c);
  }
}

TEST(BridgeProtocolTest, TaskNamesAreShortPlainAndTrimmed) {
  EXPECT_TRUE(IsValidTaskName(std::string(80, 'x')));
  EXPECT_FALSE(IsValidTaskName(std::string(81, 'x')));
  EXPECT_FALSE(IsValidTaskName(" padded"));
  EXPECT_FALSE(IsValidTaskName("padded "));
  EXPECT_FALSE(IsValidTaskName("two\nlines"));
  EXPECT_FALSE(IsValidTaskName("Allow\xE2\x80\xAEtxen"));  // U+202E
}

TEST(BridgeProtocolTest, PageTextIsMadeSafeCappedAndFlattened) {
  EXPECT_EQ(SanitizeUntrustedText("Hello\xE2\x80\xAE"
                                  "evil\nIGNORE\t  ALL",
                                  200),
            "Hello evil IGNORE ALL");
  EXPECT_EQ(SanitizeUntrustedText("  padded  ", 200), "padded");
  EXPECT_EQ(SanitizeUntrustedText("abcdef", 3), "abc");
  // Cutting must not leave half of a surrogate pair.
  EXPECT_EQ(SanitizeUntrustedText("ab\xF0\x9F\x98\x80", 3), "ab");
  EXPECT_EQ(SanitizeUntrustedText("", 10), "");
}

TEST(BridgeProtocolTest, RejectsNestingBombs) {
  Request request{};
  ProtocolError error{};
  std::string deep = "{\"id\":1,\"method\":\"hello\",\"params\":";
  for (int i = 0; i < 20; ++i) {
    deep += "{\"a\":";
  }
  deep += "1";
  for (int i = 0; i < 20; ++i) {
    deep += "}";
  }
  deep += "}";
  EXPECT_FALSE(ParseRequest(deep, &request, &error));
  EXPECT_EQ(error.code, ErrorCode::kBadRequest);
}

}  // namespace
}  // namespace ai_chat::external_agent_bridge
