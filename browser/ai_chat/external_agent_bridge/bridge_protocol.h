// Copyright (c) 2026 The Brave Authors. All rights reserved.
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this file,
// You can obtain one at https://mozilla.org/MPL/2.0/.

#ifndef BRAVE_BROWSER_AI_CHAT_EXTERNAL_AGENT_BRIDGE_BRIDGE_PROTOCOL_H_
#define BRAVE_BROWSER_AI_CHAT_EXTERNAL_AGENT_BRIDGE_BRIDGE_PROTOCOL_H_

#include <string>

#include "base/values.h"

namespace ai_chat::external_agent_bridge {

inline constexpr int kProtocolVersion = 1;
inline constexpr size_t kMaxLineLength = 65536;

enum class ErrorCode {
  kBadRequest,
  kUnauthorized,
  kUnsupportedProtocol,
  kUnknownMethod,
  kNotFound,
  kSessionNotFound,
  kConsentDenied,
  kConsentTimeout,
  kLimitExceeded,
  kNotPermitted,
  kFailed,
  kInternal,
};

struct Request {
  int id;
  std::string method;
  base::DictValue params;
};

struct ProtocolError {
  ErrorCode code;
  std::string message;
  bool close_connection;
};

bool ParseRequest(const std::string& line,
                  Request* request,
                  ProtocolError* error);
std::string ErrorCodeName(ErrorCode code);
std::string SerializeSuccess(int id, base::DictValue result);
std::string SerializeError(int id, ErrorCode code, std::string message);
bool IsValidClientName(const std::string& value);
bool IsValidTaskName(const std::string& value);
bool IsValidOrigin(const std::string& value);
bool IsValidSessionId(const std::string& value);
bool IsKnownMethod(const std::string& value);

}  // namespace ai_chat::external_agent_bridge

#endif  // BRAVE_BROWSER_AI_CHAT_EXTERNAL_AGENT_BRIDGE_BRIDGE_PROTOCOL_H_
