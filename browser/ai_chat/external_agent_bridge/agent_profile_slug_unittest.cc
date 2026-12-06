// Copyright (c) 2026 The Brave Authors. All rights reserved.
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this file,
// You can obtain one at https://mozilla.org/MPL/2.0/.

#include <string>

#include "base/files/file_path.h"
#include "brave/components/constants/ai_chat_agent_profile.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace brave {
namespace {

base::FilePath UserData(const std::string& dir) {
  return base::FilePath::FromUTF8Unsafe("/data/Brave")
      .Append(base::FilePath::FromUTF8Unsafe(dir));
}

TEST(AIChatAgentProfileSlugTest, AcceptsLowercaseDigitsAndInnerHyphens) {
  EXPECT_TRUE(IsValidAIChatAgentProfileSlug("work"));
  EXPECT_TRUE(IsValidAIChatAgentProfileSlug("work-2"));
  EXPECT_TRUE(IsValidAIChatAgentProfileSlug("2"));
  EXPECT_TRUE(IsValidAIChatAgentProfileSlug(std::string(24, 'a')));
}

TEST(AIChatAgentProfileSlugTest, RejectsAnythingThatCouldEscapeOrCollide) {
  EXPECT_FALSE(IsValidAIChatAgentProfileSlug(""));
  EXPECT_FALSE(IsValidAIChatAgentProfileSlug(std::string(25, 'a')));
  EXPECT_FALSE(IsValidAIChatAgentProfileSlug("-work"));
  EXPECT_FALSE(IsValidAIChatAgentProfileSlug("Work"));
  EXPECT_FALSE(IsValidAIChatAgentProfileSlug("a_b"));
  EXPECT_FALSE(IsValidAIChatAgentProfileSlug("a b"));
  EXPECT_FALSE(IsValidAIChatAgentProfileSlug("a/b"));
  EXPECT_FALSE(IsValidAIChatAgentProfileSlug(".."));
  EXPECT_FALSE(IsValidAIChatAgentProfileSlug("é"));
}

TEST(AIChatAgentProfileSlugTest, DirectoryNamesRoundTrip) {
  EXPECT_EQ(GetAIChatAgentProfileDirName("").AsUTF8Unsafe(),
            "ai_chat_agent_profile");
  EXPECT_EQ(GetAIChatAgentProfileDirName("work").AsUTF8Unsafe(),
            "ai_chat_agent_profile_work");
  for (const char* slug : {"", "work", "home-2"}) {
    const auto parsed = GetAIChatAgentProfileSlug(
        UserData(GetAIChatAgentProfileDirName(slug).AsUTF8Unsafe()));
    ASSERT_TRUE(parsed.has_value()) << slug;
    EXPECT_EQ(*parsed, slug);
  }
}

TEST(AIChatAgentProfileSlugTest, OnlyAgentProfileDirectoriesAreRecognised) {
  EXPECT_TRUE(IsAIChatAgentProfilePath(UserData("ai_chat_agent_profile")));
  EXPECT_TRUE(IsAIChatAgentProfilePath(UserData("ai_chat_agent_profile_work")));
  // Ordinary and look-alike profiles are not agent profiles.
  EXPECT_FALSE(IsAIChatAgentProfilePath(UserData("Default")));
  EXPECT_FALSE(IsAIChatAgentProfilePath(UserData("Profile 1")));
  EXPECT_FALSE(IsAIChatAgentProfilePath(UserData("ai_chat_agent_profile_")));
  EXPECT_FALSE(
      IsAIChatAgentProfilePath(UserData("ai_chat_agent_profile_Work")));
  EXPECT_FALSE(IsAIChatAgentProfilePath(UserData("ai_chat_agent_profile2")));
  EXPECT_FALSE(IsAIChatAgentProfilePath(UserData("my_ai_chat_agent_profile")));
}

}  // namespace
}  // namespace brave
