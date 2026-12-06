// Copyright (c) 2026 The Brave Authors. All rights reserved.
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this file,
// You can obtain one at https://mozilla.org/MPL/2.0/.

#include "brave/browser/ai_chat/external_agent_bridge/bridge_protocol.h"

#include <algorithm>
#include <cctype>
#include <utility>

#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "third_party/icu/source/common/unicode/uchar.h"
#include "third_party/icu/source/common/unicode/utf16.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace ai_chat::external_agent_bridge {
namespace {
void Fail(ProtocolError* error,
          ErrorCode code,
          const char* message,
          bool close = true) {
  *error = ProtocolError{code, message, close};
}
}  // namespace

bool ParseRequest(const std::string& line,
                  Request* request,
                  ProtocolError* error) {
  if (line.size() > kMaxLineLength) {
    Fail(error, ErrorCode::kBadRequest, "Request line is too long");
    return false;
  }
  // Requests are flat; a small depth limit rejects nesting bombs.
  auto value =
      base::JSONReader::Read(line, base::JSON_PARSE_RFC, kMaxRequestDepth);
  if (!value || !value->is_dict()) {
    Fail(error, ErrorCode::kBadRequest, "Request must be a JSON object");
    return false;
  }
  const auto& dict = value->GetDict();
  const base::Value* id = dict.Find("id");
  const std::string* method = dict.FindString("method");
  const base::DictValue* params = dict.FindDict("params");
  if (!id || !id->is_int() || !method || !params) {
    Fail(error, ErrorCode::kBadRequest,
         "Request requires integer id, string method and object params");
    return false;
  }
  if (!IsKnownMethod(*method)) {
    Fail(error, ErrorCode::kUnknownMethod, "Unknown method");
    return false;
  }
  request->id = id->GetInt();
  request->method = *method;
  request->params = params->Clone();
  return true;
}

std::string ErrorCodeName(ErrorCode code) {
  switch (code) {
    case ErrorCode::kBadRequest:
      return "bad_request";
    case ErrorCode::kUnauthorized:
      return "unauthorized";
    case ErrorCode::kUnsupportedProtocol:
      return "unsupported_protocol";
    case ErrorCode::kUnknownMethod:
      return "unknown_method";
    case ErrorCode::kNotFound:
      return "not_found";
    case ErrorCode::kSessionNotFound:
      return "session_not_found";
    case ErrorCode::kConsentDenied:
      return "consent_denied";
    case ErrorCode::kConsentTimeout:
      return "consent_timeout";
    case ErrorCode::kLimitExceeded:
      return "limit_exceeded";
    case ErrorCode::kNotPermitted:
      return "not_permitted";
    case ErrorCode::kFailed:
      return "failed";
    case ErrorCode::kInternal:
      return "internal";
  }
}

std::string SerializeSuccess(int id, base::DictValue result) {
  base::DictValue response;
  response.Set("id", id);
  response.Set("result", std::move(result));
  return base::WriteJson(response).value_or("{}") + "\n";
}

std::string SerializeError(int id, ErrorCode code, std::string message) {
  base::DictValue detail;
  detail.Set("code", ErrorCodeName(code));
  detail.Set("message", std::move(message));
  base::DictValue response;
  response.Set("id", id);
  response.Set("error", std::move(detail));
  return base::WriteJson(response).value_or("{}") + "\n";
}

bool IsValidClientName(const std::string& value) {
  return value.size() >= 1 && value.size() <= 64 &&
         std::all_of(value.begin(), value.end(), [](unsigned char c) {
           return std::isalnum(c) || c == '.' || c == '_' || c == '-' ||
                  c == ' ';
         });
}

bool IsSafeDisplayText(std::u16string_view text) {
  for (size_t i = 0; i < text.size();) {
    UChar32 c;
    U16_NEXT(text, i, text.size(), c);
    switch (u_charType(c)) {
      // Controls, line breaks, invisible formatting (zero-width, bidi
      // overrides and isolates), lone surrogates, and code points with no
      // defined meaning can hide or reorder text.
      case U_CONTROL_CHAR:
      case U_FORMAT_CHAR:
      case U_LINE_SEPARATOR:
      case U_PARAGRAPH_SEPARATOR:
      case U_SURROGATE:
      case U_UNASSIGNED:
      case U_PRIVATE_USE_CHAR:
        return false;
      default:
        break;
    }
  }
  return true;
}

std::string SanitizeUntrustedText(std::string_view text, size_t max_units) {
  std::u16string utf16 = base::UTF8ToUTF16(text);
  // Anything that is not safe to display becomes a space, so a page cannot
  // smuggle hidden or reordered text through a title.
  std::u16string cleaned;
  cleaned.reserve(utf16.size());
  for (size_t i = 0; i < utf16.size();) {
    const size_t start = i;
    UChar32 c;
    U16_NEXT(utf16, i, utf16.size(), c);
    const std::u16string_view piece =
        std::u16string_view(utf16).substr(start, i - start);
    if (IsSafeDisplayText(piece)) {
      cleaned.append(piece);
    } else {
      cleaned.push_back(u' ');
    }
  }
  std::u16string collapsed = base::CollapseWhitespace(
      cleaned, /*trim_sequences_with_line_breaks=*/true);
  base::TrimWhitespace(collapsed, base::TRIM_ALL, &collapsed);
  if (collapsed.size() > max_units) {
    collapsed.resize(max_units);
    // Do not leave half of a surrogate pair.
    if (!collapsed.empty() && U16_IS_LEAD(collapsed.back())) {
      collapsed.pop_back();
    }
  }
  return base::UTF16ToUTF8(collapsed);
}

bool IsValidTaskName(const std::string& value) {
  // Shown in the consent dialog and in trusted browser UI, so it must be short
  // plain text that cannot be disguised or made to read as something else.
  const std::u16string name = base::UTF8ToUTF16(value);
  return !name.empty() && name.size() <= kMaxTaskNameUnits &&
         IsSafeDisplayText(name) && name.front() != u' ' && name.back() != u' ';
}

bool IsValidOrigin(const std::string& value) {
  GURL url(value);
  if (!url.is_valid() || url.has_ref() || url.has_query() ||
      url.has_username() || url.has_password() || url.path() != "/") {
    return false;
  }
  const url::Origin origin = url::Origin::Create(url);
  return !origin.opaque() && (url.SchemeIsHTTPOrHTTPS());
}

bool IsKnownMethod(const std::string& value) {
  return value == "hello" || value == "session.close" ||
         value == "space.create" || value == "space.createTab" ||
         value == "space.observe" || value == "space.setAction" ||
         value == "space.status" || value == "space.finish" ||
         value == "space.navigate" || value == "space.moveMouse" ||
         value == "space.click";
}

bool IsValidSessionId(const std::string& value) {
  return value.size() == 32 &&
         std::all_of(value.begin(), value.end(),
                     [](unsigned char c) { return std::isxdigit(c); });
}

}  // namespace ai_chat::external_agent_bridge
