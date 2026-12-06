/* Copyright (c) 2026 The Brave Authors. All rights reserved.
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this file,
 * You can obtain one at https://mozilla.org/MPL/2.0/. */

#ifndef BRAVE_COMPONENTS_CONSTANTS_AI_CHAT_AGENT_PROFILE_H_
#define BRAVE_COMPONENTS_CONSTANTS_AI_CHAT_AGENT_PROFILE_H_

#include <optional>
#include <string>
#include <string_view>

#include "base/files/file_path.h"
#include "brave/components/ai_chat/core/common/buildflags/buildflags.h"

#if BUILDFLAG(ENABLE_BRAVE_AI_CHAT_AGENT_PROFILE)
namespace brave {

// AI browsing (agent) profiles are isolated profiles under the user data dir.
// The default one lives in "ai_chat_agent_profile"; further ones, which keep
// their own cookies and sessions, live in "ai_chat_agent_profile_<slug>".
//
// A slug is 1-24 characters of [a-z0-9-], starting with a letter or digit.
inline constexpr size_t kMaxAIChatAgentProfileSlugLength = 24;

bool IsValidAIChatAgentProfileSlug(std::string_view slug);

// The directory name (relative to the user data dir) for `slug`; the empty
// slug is the default profile. Callers must have validated `slug`.
base::FilePath GetAIChatAgentProfileDirName(std::string_view slug);

// The slug of the agent profile at `profile_path` ("" for the default one), or
// nullopt when the path is not an agent profile.
std::optional<std::string> GetAIChatAgentProfileSlug(
    const base::FilePath& profile_path);

inline bool IsAIChatAgentProfilePath(const base::FilePath& profile_path) {
  return GetAIChatAgentProfileSlug(profile_path).has_value();
}

}  // namespace brave
#endif  // BUILDFLAG(ENABLE_BRAVE_AI_CHAT_AGENT_PROFILE)

#endif  // BRAVE_COMPONENTS_CONSTANTS_AI_CHAT_AGENT_PROFILE_H_
