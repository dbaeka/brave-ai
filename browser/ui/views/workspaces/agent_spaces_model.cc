/* Copyright (c) 2026 The Brave Authors. All rights reserved.
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this file,
 * You can obtain one at https://mozilla.org/MPL/2.0/. */

#include "brave/browser/ui/views/workspaces/agent_spaces_model.h"

#if BUILDFLAG(ENABLE_BRAVE_AI_CHAT_AGENT_PROFILE)
#include <algorithm>
#include <utility>

#include "base/notreached.h"
#include "base/strings/utf_string_conversions.h"
#include "brave/browser/ai_chat/external_agent_task_registry_factory.h"
#include "brave/browser/ui/views/agent_overlay/agent_overlay_prefs.h"
#include "brave/components/constants/ai_chat_agent_profile.h"
#include "brave/ui/color/nala/nala_color_id.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model_delegate.h"
#include "components/grit/brave_components_strings.h"
#include "components/prefs/pref_service.h"
#include "components/tabs/public/tab_interface.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/base_window.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/ui_base_types.h"
#include "ui/gfx/geometry/rect.h"

namespace workspaces {

std::u16string AgentSpacesModel::Entry::ProfileLabel() const {
  return slug.empty()
             ? l10n_util::GetStringUTF16(IDS_AGENT_PROFILE_DEFAULT_LABEL)
             : base::UTF8ToUTF16(slug);
}

std::u16string AgentSpacesModel::Entry::StatusText() const {
  using SpaceState = ai_chat::ExternalAgentTaskRegistry::SpaceState;
  switch (space.state) {
    case SpaceState::kAgentControl:
      return space.action_summary.empty()
                 ? l10n_util::GetStringUTF16(IDS_AGENT_SPACE_STATUS_AGENT)
                 : space.action_summary;
    case SpaceState::kUserControl:
      return l10n_util::GetStringUTF16(IDS_AGENT_SPACE_STATUS_USER);
    case SpaceState::kUserOwned:
      return l10n_util::GetStringUTF16(IDS_AGENT_SPACE_STATUS_STOPPED);
  }
  NOTREACHED();
}

std::u16string AgentSpacesModel::Entry::Subtitle() const {
  std::u16string detail = space.client_label;
  if (!IsDefaultProfile()) {
    detail = detail.empty() ? ProfileLabel() : detail + u" · " + ProfileLabel();
  }
  return detail.empty()
             ? StatusText()
             : l10n_util::GetStringFUTF16(IDS_AGENT_SPACE_SUBTITLE_WITH_DETAIL,
                                          StatusText(), detail);
}

ui::ColorVariant AgentSpacesModel::Entry::StatusColor() const {
  using SpaceState = ai_chat::ExternalAgentTaskRegistry::SpaceState;
  // The profile is gone: the space is about to disappear too.
  if (space.state == SpaceState::kUserOwned || !profile) {
    return nala::kColorIconDisabled;
  }
  const int rgb =
      ai_chat::agent_overlay_prefs::GetColors(
          profile->GetPrefs(), space.state == SpaceState::kUserControl)
          .front();
  return SkColorSetRGB((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF);
}

AgentSpacesModel::AgentSpacesModel(base::RepeatingClosure on_changed)
    : on_changed_(std::move(on_changed)) {
  if (ProfileManager* manager = g_browser_process->profile_manager()) {
    profile_manager_observation_.Observe(manager);
  }
  Resubscribe();
}

AgentSpacesModel::~AgentSpacesModel() = default;

void AgentSpacesModel::OnProfileAdded(Profile* profile) {
  if (!profile->IsOffTheRecord() && profile->IsAIChatAgent()) {
    Resubscribe();
    on_changed_.Run();
  }
}

void AgentSpacesModel::Resubscribe() {
  ProfileManager* manager = g_browser_process->profile_manager();
  if (!manager) {
    return;
  }
  std::map<base::FilePath, base::CallbackListSubscription> fresh;
  for (Profile* profile : manager->GetLoadedProfiles()) {
    if (profile->IsOffTheRecord() || !profile->IsAIChatAgent()) {
      continue;
    }
    auto* registry =
        ai_chat::ExternalAgentTaskRegistryFactory::GetForProfile(profile);
    if (!registry) {
      continue;
    }
    auto existing = subscriptions_.find(profile->GetPath());
    if (existing != subscriptions_.end()) {
      fresh.emplace(profile->GetPath(), std::move(existing->second));
      continue;
    }
    fresh.emplace(profile->GetPath(),
                  registry->AddSpacesChangedCallback(base::BindRepeating(
                      [](base::WeakPtr<AgentSpacesModel> model) {
                        if (model) {
                          // A change may also mean a profile came or went.
                          model->Resubscribe();
                          model->on_changed_.Run();
                        }
                      },
                      weak_factory_.GetWeakPtr())));
  }
  subscriptions_ = std::move(fresh);
}

std::vector<AgentSpacesModel::Entry> AgentSpacesModel::GetEntries() const {
  std::vector<Entry> entries;
  ProfileManager* manager = g_browser_process->profile_manager();
  if (!manager) {
    return entries;
  }
  std::vector<Profile*> profiles;
  for (Profile* profile : manager->GetLoadedProfiles()) {
    if (!profile->IsOffTheRecord() && profile->IsAIChatAgent()) {
      profiles.push_back(profile);
    }
  }
  // The default profile first, then the named ones alphabetically.
  std::ranges::sort(profiles, [](Profile* a, Profile* b) {
    const std::string slug_a =
        brave::GetAIChatAgentProfileSlug(a->GetPath()).value_or("");
    const std::string slug_b =
        brave::GetAIChatAgentProfileSlug(b->GetPath()).value_or("");
    return slug_a < slug_b;
  });
  for (Profile* profile : profiles) {
    auto* registry =
        ai_chat::ExternalAgentTaskRegistryFactory::GetForProfile(profile);
    if (!registry) {
      continue;
    }
    for (auto& space : registry->GetSpaces()) {
      Entry entry;
      entry.profile_path = profile->GetPath();
      entry.slug = brave::GetAIChatAgentProfileSlug(profile->GetPath())
                       .value_or(std::string());
      entry.profile = profile->GetWeakPtr();
      entry.space = std::move(space);
      entries.push_back(std::move(entry));
    }
  }
  return entries;
}

// static
ai_chat::ExternalAgentTaskRegistry* AgentSpacesModel::RegistryFor(
    const Entry& entry) {
  Profile* profile = entry.profile.get();
  if (!profile) {
    if (ProfileManager* manager = g_browser_process->profile_manager()) {
      profile = manager->GetProfileByPath(entry.profile_path);
    }
  }
  return profile
             ? ai_chat::ExternalAgentTaskRegistryFactory::GetForProfile(profile)
             : nullptr;
}

// static
bool AgentSpacesModel::Pause(const Entry& entry) {
  auto* registry = RegistryFor(entry);
  return registry && registry->PauseForUser(entry.space.id);
}

// static
bool AgentSpacesModel::Resume(const Entry& entry) {
  auto* registry = RegistryFor(entry);
  return registry && registry->ResumeFromUser(entry.space.id);
}

// static
bool AgentSpacesModel::Stop(const Entry& entry) {
  auto* registry = RegistryFor(entry);
  return registry && registry->StopForUser(entry.space.id);
}

namespace {

// The window that holds the space's tabs.
BrowserWindowInterface* WindowOf(const AgentSpacesModel::Entry& entry,
                                 tabs::TabInterface** tab) {
  *tab = entry.space.tabs.empty() ? nullptr : entry.space.tabs.front().Get();
  BrowserWindowInterface* browser =
      *tab ? (*tab)->GetBrowserWindowInterface() : nullptr;
  return browser && browser->GetTabStripModel() && browser->GetWindow()
             ? browser
             : nullptr;
}

}  // namespace

// static
bool AgentSpacesModel::Activate(const Entry& entry,
                                BrowserWindowInterface* from) {
  tabs::TabInterface* tab = nullptr;
  BrowserWindowInterface* browser = WindowOf(entry, &tab);
  if (!browser) {
    return false;
  }
  // Like switching spaces in place: the space takes the frame of the window
  // the user is in. The window they leave stays open behind it.
  if (from && from != browser && from->GetWindow()) {
    ui::BaseWindow* source = from->GetWindow();
    ui::BaseWindow* target = browser->GetWindow();
    target->SetBounds(source->GetBounds());
    if (source->IsMaximized()) {
      target->Maximize();
    }
  }
  browser->GetTabStripModel()->ActivateTab(tab);
  browser->GetWindow()->Activate();
  return true;
}

// static
bool AgentSpacesModel::OpenInNewWindow(const Entry& entry,
                                       BrowserWindowInterface* from) {
  tabs::TabInterface* tab = nullptr;
  BrowserWindowInterface* browser = WindowOf(entry, &tab);
  if (!browser) {
    return false;
  }
  // A space is a window of its own already; this shows it as a separate
  // window next to the one the user is in, instead of in its place.
  if (from && from != browser && from->GetWindow()) {
    gfx::Rect bounds = from->GetWindow()->GetBounds();
    bounds.Offset(kNewWindowOffset, kNewWindowOffset);
    browser->GetWindow()->SetBounds(bounds);
  }
  return Activate(entry, /*from=*/nullptr);
}

}  // namespace workspaces
#endif  // BUILDFLAG(ENABLE_BRAVE_AI_CHAT_AGENT_PROFILE)
