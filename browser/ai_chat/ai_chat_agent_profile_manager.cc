// Copyright (c) 2025 The Brave Authors. All rights reserved.
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this file,
// You can obtain one at https://mozilla.org/MPL/2.0/.

#include "brave/browser/ai_chat/ai_chat_agent_profile_manager.h"

#include <optional>
#include <string>

#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/strings/strcat.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/thread_pool.h"
#include "brave/browser/ai_chat/ai_chat_agent_profile_helper.h"
#include "brave/components/ai_chat/core/browser/utils.h"
#include "brave/components/ai_chat/core/common/buildflags/buildflags.h"
#include "brave/components/ai_chat/core/common/features.h"
#include "brave/components/brave_origin/brave_origin_policy_manager.h"
#include "brave/components/brave_origin/brave_origin_utils.h"
#include "brave/components/brave_origin/profile_id.h"
#include "brave/components/constants/ai_chat_agent_profile.h"
#include "brave/components/constants/brave_constants.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "components/policy/policy_constants.h"
#include "third_party/skia/include/core/SkColor.h"

#if !BUILDFLAG(IS_ANDROID)
#include "base/task/single_thread_task_runner.h"
#include "base/time/time.h"
#include "brave/browser/ai_chat/external_agent_task_registry.h"
#include "brave/browser/ai_chat/external_agent_task_registry_factory.h"
#include "chrome/browser/themes/theme_service.h"
#include "chrome/browser/themes/theme_service_factory.h"
#endif

static_assert(BUILDFLAG(ENABLE_BRAVE_AI_CHAT_AGENT_PROFILE));

namespace ai_chat {

namespace {

#if !BUILDFLAG(IS_ANDROID)
const SkColor kAIChatAgentProfileThemeColor = SkColorSetRGB(253, 58, 122);
#endif

const char16_t kAIChatAgentProfileName[] = u"AI browsing";

}  // namespace

AIChatAgentProfileManager::AIChatAgentProfileManager(
    ProfileManager* profile_manager)
    : profile_manager_(profile_manager) {
  CHECK(profile_manager_);
  CHECK(ai_chat::features::IsAIChatAgentProfileEnabled());
  profile_manager_->GetProfileAttributesStorage().AddObserver(this);
  profile_manager_->AddObserver(this);
}

AIChatAgentProfileManager::~AIChatAgentProfileManager() {
  profile_manager_->RemoveObserver(this);
  profile_manager_->GetProfileAttributesStorage().RemoveObserver(this);
}

void AIChatAgentProfileManager::OnProfileAdded(
    const base::FilePath& profile_path) {
  if (brave::IsAIChatAgentProfilePath(profile_path)) {
    // Some actions we might want to do only if the profile is new, but we
    // can't access the Profile here yet. Wait for ProfileManager to call
    // OnProfileAdded(Profile*) and remember it's new.
    is_added_profile_new_ai_chat_agent_profile_ = true;
  }
}

void AIChatAgentProfileManager::OnProfileAdded(Profile* profile) {
#if !BUILDFLAG(IS_ANDROID)
  // External programs reach AI browsing spaces through the bridge, which the
  // default AI browsing profile hosts. Once that profile exists, load it in the
  // background (no window) along with the user's own profile, so the user never
  // has to be in the AI browsing profile for a program to use it.
  if (!profile->IsAIChatAgent() && profile->IsRegularProfile() &&
      features::IsAIChatAgentProfileEnabled()) {
    const base::FilePath agent_path = profile_manager_->user_data_dir().Append(
        brave::GetAIChatAgentProfileDirName(std::string()));
    base::ThreadPool::PostTaskAndReplyWithResult(
        FROM_HERE, {base::MayBlock(), base::TaskPriority::BEST_EFFORT},
        base::BindOnce(&base::DirectoryExists, agent_path),
        base::BindOnce([](bool exists) {
          if (exists) {
            GetOrCreateAIChatAgentProfile(std::string(), base::DoNothing());
          }
        }));
    return;
  }
#endif
  if (!profile->IsAIChatAgent()) {
    return;
  }

#if !BUILDFLAG(IS_ANDROID)
  // Spaces the user pinned come back in background windows, a moment after
  // the profile is up so that start-up is not slowed.
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE,
      base::BindOnce(
          [](base::WeakPtr<Profile> weak_profile) {
            if (weak_profile) {
              ExternalAgentTaskRegistryFactory::GetForProfile(
                  weak_profile.get())
                  ->RestorePinnedSpaces();
            }
          },
          profile->GetWeakPtr()),
      base::Seconds(3));
#endif

  // Brave Origin manages AI Chat as a profile-scoped policy that might default
  // to disabled for newly-created profiles. The agent profile is only ever
  // opened from a source profile that already has AI Chat enabled, so ensure AI
  // Chat is enabled for the agent profile here. This runs every time the agent
  // profile is loaded - not only when it is first created - so it also repairs
  // agent profiles created before this fix shipped with AI Chat left disabled.
  // Without it the agent profile's AIChatService would be null. The value is
  // persisted per profile id in local state.
  if (brave_origin::IsBraveOriginPurchased()) {
    auto* policy_manager =
        brave_origin::BraveOriginPolicyManager::GetInstance();
    const std::string profile_id =
        brave_origin::GetProfileId(profile->GetPath());
    // Only write when it isn't already enabled. OnProfileAdded runs on every
    // agent profile load, and SetPolicyValue() always notifies observers (which
    // triggers a policy refresh), so avoid the redundant notification when the
    // value is unchanged.
    // optional<bool> return is for unknown policy keys, not for unset values,
    // so we can safely assume GetPolicyValue will return the set value or the
    // default value itself.
    if (policy_manager->GetPolicyValue(policy::key::kBraveAIChatEnabled,
                                       profile_id) == false) {
      policy_manager->SetPolicyValue(policy::key::kBraveAIChatEnabled,
                                     /*value=*/true, profile_id);
    }
  }

  // The remaining setup only applies the first time the agent profile is
  // created.
  if (!is_added_profile_new_ai_chat_agent_profile_) {
    return;
  }
  is_added_profile_new_ai_chat_agent_profile_ = false;

  // Only opt the agent profile in to AI Chat if another (source) profile has
  // already opted in. Otherwise the user should go through the opt-in flow in
  // the agent profile itself.
  if (HasAnyOtherProfileOptedIn(profile)) {
    ai_chat::SetUserOptedIn(profile->GetPrefs(), true);
  }

  // Set profile name so that the user can identify the profile
  // in the various profile list UIs.
  // TODO(https://github.com/brave/brave-browser/issues/48164): set an avatar
  // Extra isolated sessions carry their slug so they can be told apart.
  std::u16string profile_name = kAIChatAgentProfileName;
  if (std::optional<std::string> slug =
          brave::GetAIChatAgentProfileSlug(profile->GetPath());
      slug && !slug->empty()) {
    profile_name =
        base::StrCat({profile_name, u" (", base::UTF8ToUTF16(*slug), u")"});
  }
  profile_manager_->GetProfileAttributesStorage()
      .GetProfileAttributesWithPath(profile->GetPath())
      ->SetLocalProfileName(profile_name, false);

#if !BUILDFLAG(IS_ANDROID)
  // Set theme
  auto* theme_service = ThemeServiceFactory::GetForProfile(profile);
  theme_service->SetUserColor(kAIChatAgentProfileThemeColor);
#endif
}

bool AIChatAgentProfileManager::HasAnyOtherProfileOptedIn(
    Profile* agent_profile) const {
  for (Profile* profile : profile_manager_->GetLoadedProfiles()) {
    if (profile == agent_profile) {
      continue;
    }
    if (ai_chat::HasUserOptedIn(profile->GetPrefs())) {
      return true;
    }
  }
  return false;
}

}  // namespace ai_chat
