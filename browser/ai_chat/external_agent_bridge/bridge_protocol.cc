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
#include "base/strings/utf_string_conversions.h"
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
  auto value = base::JSONReader::Read(line, base::JSON_PARSE_RFC);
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

bool IsValidTaskName(const std::string& value) {
  return !value.empty() && base::UTF8ToUTF16(value).size() <= 256;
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
         value == "space.status" || value == "space.finish";
}

bool IsValidSessionId(const std::string& value) {
  return value.size() == 32 &&
         std::all_of(value.begin(), value.end(),
                     [](unsigned char c) { return std::isxdigit(c); });
}

}  // namespace ai_chat::external_agent_bridge
