/* Copyright (c) 2026 The Brave Authors. All rights reserved.
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this file,
 * You can obtain one at https://mozilla.org/MPL/2.0/. */

#include "brave/components/constants/ai_chat_agent_profile.h"

#if BUILDFLAG(ENABLE_BRAVE_AI_CHAT_AGENT_PROFILE)
#include <algorithm>
#include <string>

#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "brave/components/constants/brave_constants.h"

namespace brave {
namespace {

bool IsSlugCharacter(char c) {
  return base::IsAsciiLower(c) || base::IsAsciiDigit(c) || c == '-';
}

}  // namespace

bool IsValidAIChatAgentProfileSlug(std::string_view slug) {
  if (slug.empty() || slug.size() > kMaxAIChatAgentProfileSlugLength ||
      slug.front() == '-') {
    return false;
  }
  return std::ranges::all_of(slug, IsSlugCharacter);
}

base::FilePath GetAIChatAgentProfileDirName(std::string_view slug) {
  const std::string base_name =
      base::FilePath(kAIChatAgentProfileDir).AsUTF8Unsafe();
  return base::FilePath::FromUTF8Unsafe(
      slug.empty() ? base_name : base::StrCat({base_name, "_", slug}));
}

std::optional<std::string> GetAIChatAgentProfileSlug(
    const base::FilePath& profile_path) {
  const std::string name = profile_path.BaseName().AsUTF8Unsafe();
  const std::string base_name =
      base::FilePath(kAIChatAgentProfileDir).AsUTF8Unsafe();
  if (name == base_name) {
    return std::string();
  }
  const std::string prefix = base::StrCat({base_name, "_"});
  if (!name.starts_with(prefix)) {
    return std::nullopt;
  }
  std::string slug = name.substr(prefix.size());
  if (!IsValidAIChatAgentProfileSlug(slug)) {
    return std::nullopt;
  }
  return slug;
}

}  // namespace brave
#endif  // BUILDFLAG(ENABLE_BRAVE_AI_CHAT_AGENT_PROFILE)
