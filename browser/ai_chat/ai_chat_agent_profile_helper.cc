// Copyright (c) 2025 The Brave Authors. All rights reserved.
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this file,
// You can obtain one at https://mozilla.org/MPL/2.0/.

#include "brave/browser/ai_chat/ai_chat_agent_profile_helper.h"

#include "base/path_service.h"
#include "brave/components/ai_chat/core/browser/utils.h"
#include "brave/components/ai_chat/core/common/buildflags/buildflags.h"
#include "brave/components/ai_chat/core/common/features.h"
#include "brave/components/constants/ai_chat_agent_profile.h"
#include "brave/components/constants/brave_constants.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/common/chrome_paths.h"

#if !BUILDFLAG(IS_ANDROID)
#include "base/functional/callback_helpers.h"
#include "base/logging.h"
#include "chrome/browser/profiles/profile_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#endif

static_assert(BUILDFLAG(ENABLE_BRAVE_AI_CHAT_AGENT_PROFILE));

namespace ai_chat {

namespace {

#if !BUILDFLAG(IS_ANDROID)
void OpenBrowserWindowAndSidePanel(
    base::OnceCallback<void(BrowserWindowInterface*)> callback,
    Profile* profile) {
  if (!profile) {
    DLOG(ERROR) << "Could not create profile";
    std::move(callback).Run(nullptr);
    return;
  }

  // Open browser window
  profiles::OpenBrowserWindowForProfile(
      base::BindOnce(
          [](base::OnceCallback<void(BrowserWindowInterface*)> callback,
             BrowserWindowInterface* browser_window) {
            if (!browser_window) {
              std::move(callback).Run(nullptr);
              return;
            }
            // Open sidebar when a browser window first opens
            // TODO(petemill): Move this to the AIChatAgentProfileManager
            // on `BrowserListObserver::OnBrowserAdded` when the kChatUI side
            // panel is global and not per-tab.
            SidePanelUI* side_panel_ui = SidePanelUI::From(browser_window);
            if (side_panel_ui) {
              side_panel_ui->Show(SidePanelEntryId::kChatUI);
            }
            std::move(callback).Run(browser_window);
          },
          std::move(callback)),
      /*always_create=*/false, /*is_new_profile=*/false,
      /*open_command_line_urls=*/false, profile);
}

base::FilePath GetAgentProfilePath(const std::string& slug) {
  // TODO(https://github.com/brave/brave-browser/issues/48188): Don't use
  // a harcoded path for the profile, use an attribute instead.
  return base::PathService::CheckedGet(chrome::DIR_USER_DATA)
      .Append(brave::GetAIChatAgentProfileDirName(slug));
}

void OpenBrowserWindowForAIChatAgentProfileWithCallback(
    Profile& from_profile,
    const std::string& slug,
    base::OnceCallback<void(BrowserWindowInterface*)> callback) {
  CHECK(IsAIChatEnabled(from_profile.GetPrefs()));
  CHECK(!from_profile.IsAIChatAgent());
  CHECK(slug.empty() || brave::IsValidAIChatAgentProfileSlug(slug));
  // This should not be called if the feature is disabled
  if (!features::IsAIChatAgentProfileEnabled()) {
    DLOG(ERROR) << __func__ << " AI Chat Agent Profile feature is disabled";
    std::move(callback).Run(nullptr);
    return;
  }

  // We don't provide a profile-init callback because we want to ensure
  // the prefs are up to date each time.
  g_browser_process->profile_manager()->CreateProfileAsync(
      GetAgentProfilePath(slug),
      base::BindOnce(&OpenBrowserWindowAndSidePanel, std::move(callback)));
}
#endif  // !BUILDFLAG(IS_ANDROID)
}  // namespace

void OpenBrowserWindowForAIChatAgentProfile(Profile& from_profile) {
  OpenBrowserWindowForAIChatAgentProfile(from_profile, std::string());
}

void OpenBrowserWindowForAIChatAgentProfile(Profile& from_profile,
                                            const std::string& slug) {
#if BUILDFLAG(IS_ANDROID)
  NOTREACHED();
#else
  OpenBrowserWindowForAIChatAgentProfileWithCallback(from_profile, slug,
                                                     base::DoNothing());
#endif
}

#if !BUILDFLAG(IS_ANDROID)
void OpenBrowserWindowForAIChatAgentProfileForTesting(
    Profile& from_profile,
    base::OnceCallback<void(BrowserWindowInterface*)> callback) {
  OpenBrowserWindowForAIChatAgentProfileWithCallback(
      from_profile, std::string(), std::move(callback));
}

void GetOrCreateAIChatAgentProfile(
    const std::string& slug,
    base::OnceCallback<void(Profile*)> callback) {
  CHECK(slug.empty() || brave::IsValidAIChatAgentProfileSlug(slug));
  if (!features::IsAIChatAgentProfileEnabled()) {
    std::move(callback).Run(nullptr);
    return;
  }
  g_browser_process->profile_manager()->CreateProfileAsync(
      GetAgentProfilePath(slug), std::move(callback));
}
#endif

}  // namespace ai_chat
