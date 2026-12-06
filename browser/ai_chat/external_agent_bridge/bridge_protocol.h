// Copyright (c) 2026 The Brave Authors. All rights reserved.
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this file,
// You can obtain one at https://mozilla.org/MPL/2.0/.

#ifndef BRAVE_BROWSER_AI_CHAT_EXTERNAL_AGENT_BRIDGE_BRIDGE_PROTOCOL_H_
#define BRAVE_BROWSER_AI_CHAT_EXTERNAL_AGENT_BRIDGE_BRIDGE_PROTOCOL_H_

#include <string>
#include <string_view>

#include "base/values.h"

namespace ai_chat::external_agent_bridge {

inline constexpr int kProtocolVersion = 1;
inline constexpr size_t kMaxLineLength = 65536;
inline constexpr size_t kMaxRequestDepth = 8;
inline constexpr size_t kMaxTaskNameUnits = 80;
// Page text returned to the client is capped.
inline constexpr size_t kMaxPageTitleUnits = 200;
// A response must fit one 64 KiB frame: 12000 UTF-16 units are at most 36000
// bytes of text, and the links share a further 20000 bytes.
inline constexpr size_t kMaxPageTextUnits = 12000;
inline constexpr size_t kMaxPageLinkBytes = 20000;
inline constexpr size_t kMaxPageLinks = 100;
inline constexpr size_t kMaxLinkTextUnits = 120;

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
// Plain, short and not deceptive: see IsSafeDisplayText.
bool IsValidTaskName(const std::string& value);

// True when `text` has no control, line-break, invisible-formatting (zero
// width, bidi override or isolate), surrogate or unassigned code points: the
// text a client may put in trusted browser UI.
bool IsSafeDisplayText(std::u16string_view text);

// Makes text that came from a web page safe to hand to an external agent as
// data: unsafe characters become spaces, whitespace is collapsed and the
// result is at most `max_units` UTF-16 units. This does not make the text
// trustworthy; the protocol marks such fields as untrusted for the client.
std::string SanitizeUntrustedText(std::string_view text, size_t max_units);
// Like SanitizeUntrustedText, but keeps the page's line breaks. For text read
// from a page.
std::string SanitizeUntrustedPageText(std::string_view text, size_t max_units);
bool IsValidOrigin(const std::string& value);
bool IsValidSessionId(const std::string& value);
bool IsKnownMethod(const std::string& value);

}  // namespace ai_chat::external_agent_bridge

#endif  // BRAVE_BROWSER_AI_CHAT_EXTERNAL_AGENT_BRIDGE_BRIDGE_PROTOCOL_H_
