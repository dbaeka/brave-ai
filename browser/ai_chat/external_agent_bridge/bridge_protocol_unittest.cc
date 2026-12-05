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
}  // namespace
}  // namespace ai_chat::external_agent_bridge
