/* Copyright (c) 2026 The Brave Authors. All rights reserved.
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this file,
 * You can obtain one at https://mozilla.org/MPL/2.0/. */

#include "brave/browser/ui/views/workspaces/agent_spaces_model.h"

#if BUILDFLAG(ENABLE_BRAVE_AI_CHAT_AGENT_PROFILE)
#include <algorithm>
#include <optional>
#include <set>
#include <string>
#include <utility>

#include "base/functional/callback_helpers.h"
#include "base/no_destructor.h"
#include "base/notreached.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "base/values.h"
#include "brave/browser/ai_chat/ai_chat_agent_profile_helper.h"
#include "brave/browser/ai_chat/external_agent_bridge/bridge_prefs.h"
#include "brave/browser/ai_chat/external_agent_task_registry_factory.h"
#include "brave/browser/ui/views/agent_overlay/agent_overlay_prefs.h"
#include "brave/components/constants/ai_chat_agent_profile.h"
#include "brave/ui/color/nala/nala_color_id.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_manager.h"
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
  using EndReason = ai_chat::ExternalAgentTaskRegistry::EndReason;
  switch (space.state) {
    case SpaceState::kAgentControl:
      return space.action_summary.empty()
                 ? l10n_util::GetStringUTF16(IDS_AGENT_SPACE_STATUS_AGENT)
                 : space.action_summary;
    case SpaceState::kUserControl:
      return space.attention.empty()
                 ? l10n_util::GetStringUTF16(IDS_AGENT_SPACE_STATUS_USER)
                 : l10n_util::GetStringFUTF16(IDS_AGENT_SPACE_STATUS_ATTENTION,
                                              space.attention);
    case SpaceState::kUserOwned:
      // Say how the agent's part ended; a space the user made has no program
      // and was never driven, it is simply theirs.
      switch (space.end_reason) {
        case EndReason::kFinished:
          return l10n_util::GetStringUTF16(IDS_AGENT_SPACE_STATUS_FINISHED);
        case EndReason::kDisconnected:
          return l10n_util::GetStringUTF16(IDS_AGENT_SPACE_STATUS_DISCONNECTED);
        case EndReason::kStopped:
          return l10n_util::GetStringUTF16(IDS_AGENT_SPACE_STATUS_STOPPED);
        case EndReason::kNone:
          return l10n_util::GetStringUTF16(IDS_AGENT_SPACE_STATUS_YOURS);
      }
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
  if (NeedsAttention()) {
    return nala::kColorSystemfeedbackWarningIcon;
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

namespace {

// The default AI browsing profile, which hosts the bridge and keeps who may use
// it.
PrefService* HostPrefs() {
  ProfileManager* manager = g_browser_process->profile_manager();
  if (!manager) {
    return nullptr;
  }
  for (Profile* profile : manager->GetLoadedProfiles()) {
    if (!profile->IsOffTheRecord() && profile->IsAIChatAgent() &&
        brave::GetAIChatAgentProfileSlug(profile->GetPath()) ==
            std::optional<std::string>("")) {
      return profile->GetPrefs();
    }
  }
  return nullptr;
}

// Applies `change` to the preferences of every loaded AI browsing profile.
template <typename Change>
void ForEachAgentPrefs(Change change) {
  ProfileManager* manager = g_browser_process->profile_manager();
  if (!manager) {
    return;
  }
  for (Profile* profile : manager->GetLoadedProfiles()) {
    if (!profile->IsOffTheRecord() && profile->IsAIChatAgent()) {
      change(profile->GetPrefs());
    }
  }
}

struct PresetDef {
  int name_id;
  // Empty: the defaults.
  std::vector<const char*> colours;
};

const std::vector<PresetDef>& OverlayPresets() {
  static const base::NoDestructor<std::vector<PresetDef>> presets(
      std::vector<PresetDef>{
          {IDS_AGENT_ACCESS_COLOUR_SUNSET, {}},
          {IDS_AGENT_ACCESS_COLOUR_FOREST, {"#2FBF71", "#7BD88F", "#B8E986"}},
          {IDS_AGENT_ACCESS_COLOUR_VIOLET, {"#8B5CF6", "#C084FC", "#F0ABFC"}}});
  return *presets;
}

}  // namespace

// static
bool AgentSpacesModel::BridgeEnabled() {
  PrefService* prefs = HostPrefs();
  return prefs &&
         prefs->GetBoolean(ai_chat::external_agent_bridge::prefs::kEnabled);
}

// static
void AgentSpacesModel::SetBridgeEnabled(bool enabled) {
  if (PrefService* prefs = HostPrefs()) {
    prefs->SetBoolean(ai_chat::external_agent_bridge::prefs::kEnabled, enabled);
  }
}

// static
bool AgentSpacesModel::OverlayGlowEnabled() {
  PrefService* prefs = HostPrefs();
  return !prefs ||
         prefs->GetBoolean(ai_chat::agent_overlay_prefs::kGlowEnabled);
}

// static
void AgentSpacesModel::SetOverlayGlowEnabled(bool enabled) {
  ForEachAgentPrefs([&](PrefService* prefs) {
    prefs->SetBoolean(ai_chat::agent_overlay_prefs::kGlowEnabled, enabled);
  });
}

// static
bool AgentSpacesModel::OverlayDotsEnabled() {
  PrefService* prefs = HostPrefs();
  return !prefs ||
         prefs->GetBoolean(ai_chat::agent_overlay_prefs::kDotsEnabled);
}

// static
void AgentSpacesModel::SetOverlayDotsEnabled(bool enabled) {
  ForEachAgentPrefs([&](PrefService* prefs) {
    prefs->SetBoolean(ai_chat::agent_overlay_prefs::kDotsEnabled, enabled);
  });
}

// static
size_t AgentSpacesModel::OverlayPresetCount() {
  return OverlayPresets().size();
}

// static
std::u16string AgentSpacesModel::OverlayPresetName(size_t preset) {
  return l10n_util::GetStringUTF16(OverlayPresets().at(preset).name_id);
}

// static
size_t AgentSpacesModel::OverlayPreset() {
  PrefService* prefs = HostPrefs();
  if (!prefs) {
    return 0;
  }
  const int rgb =
      ai_chat::agent_overlay_prefs::GetColors(prefs, /*user_action=*/false)
          .front();
  const auto& presets = OverlayPresets();
  for (size_t i = 1; i < presets.size(); ++i) {
    int preset_rgb = 0;
    base::HexStringToInt(std::string(presets[i].colours.front()).substr(1),
                         &preset_rgb);
    if (preset_rgb == rgb) {
      return i;
    }
  }
  return 0;
}

// static
void AgentSpacesModel::SetOverlayPreset(size_t preset) {
  const PresetDef& chosen = OverlayPresets().at(preset);
  ForEachAgentPrefs([&](PrefService* prefs) {
    if (chosen.colours.empty()) {
      prefs->ClearPref(ai_chat::agent_overlay_prefs::kAgentColors);
      return;
    }
    base::ListValue colours;
    for (const char* colour : chosen.colours) {
      colours.Append(colour);
    }
    prefs->SetList(ai_chat::agent_overlay_prefs::kAgentColors,
                   std::move(colours));
  });
}

// static
std::vector<std::string> AgentSpacesModel::AllowedClients() {
  PrefService* prefs = HostPrefs();
  return prefs ? ai_chat::external_agent_bridge::prefs::GetAllowedClients(prefs)
               : std::vector<std::string>();
}

// static
void AgentSpacesModel::RevokeClient(const std::string& client) {
  if (PrefService* prefs = HostPrefs()) {
    ai_chat::external_agent_bridge::prefs::RevokeClient(prefs, client);
  }
}

// static
std::vector<std::string> AgentSpacesModel::AlwaysAskOrigins() {
  PrefService* prefs = HostPrefs();
  return prefs
             ? ai_chat::external_agent_bridge::prefs::GetAlwaysAskOrigins(prefs)
             : std::vector<std::string>();
}

// static
bool AgentSpacesModel::IsAlwaysAsk(const Entry& entry) {
  PrefService* prefs = HostPrefs();
  return prefs && ai_chat::external_agent_bridge::prefs::IsAlwaysAsk(
                      prefs, entry.space.origin.Serialize());
}

// static
void AgentSpacesModel::SetAlwaysAsk(const Entry& entry, bool ask) {
  if (PrefService* prefs = HostPrefs()) {
    ai_chat::external_agent_bridge::prefs::SetAlwaysAsk(
        prefs, entry.space.origin.Serialize(), ask);
  }
}

// static
void AgentSpacesModel::StopAskingFor(const std::string& origin) {
  if (PrefService* prefs = HostPrefs()) {
    ai_chat::external_agent_bridge::prefs::SetAlwaysAsk(prefs, origin, false);
  }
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

// static
bool AgentSpacesModel::Close(const Entry& entry) {
  auto* registry = RegistryFor(entry);
  return registry && registry->CloseSpace(entry.space.id);
}

// static
bool AgentSpacesModel::Rename(const Entry& entry, std::u16string name) {
  auto* registry = RegistryFor(entry);
  return registry && registry->RenameSpace(entry.space.id, std::move(name));
}

// static
bool AgentSpacesModel::SetPinned(const Entry& entry, bool pinned) {
  auto* registry = RegistryFor(entry);
  return registry && registry->SetPinned(entry.space.id, pinned);
}

// static
void AgentSpacesModel::CloseUnpinned(bool only_stopped) {
  AgentSpacesModel model{base::DoNothing()};
  std::set<ai_chat::ExternalAgentTaskRegistry*> registries;
  for (const Entry& entry : model.GetEntries()) {
    if (auto* registry = RegistryFor(entry)) {
      registries.insert(registry);
    }
  }
  for (auto* registry : registries) {
    registry->CloseUnpinned(only_stopped);
  }
}

// static
size_t AgentSpacesModel::CountUnpinned(bool only_stopped) {
  using SpaceState = ai_chat::ExternalAgentTaskRegistry::SpaceState;
  AgentSpacesModel model{base::DoNothing()};
  size_t count = 0;
  for (const Entry& entry : model.GetEntries()) {
    const bool driven = entry.space.state != SpaceState::kUserOwned;
    count += !entry.space.pinned && !(only_stopped && driven);
  }
  return count;
}

// static
size_t AgentSpacesModel::CountUnpinnedAgentDriven() {
  using SpaceState = ai_chat::ExternalAgentTaskRegistry::SpaceState;
  AgentSpacesModel model{base::DoNothing()};
  size_t count = 0;
  for (const Entry& entry : model.GetEntries()) {
    count += !entry.space.pinned && entry.space.state != SpaceState::kUserOwned;
  }
  return count;
}

// static
std::vector<std::string> AgentSpacesModel::ProfileSlugs() {
  std::vector<std::string> slugs = {std::string()};
  if (ProfileManager* manager = g_browser_process->profile_manager()) {
    for (ProfileAttributesEntry* entry :
         manager->GetProfileAttributesStorage().GetAllProfilesAttributes()) {
      if (std::optional<std::string> slug =
              brave::GetAIChatAgentProfileSlug(entry->GetPath());
          slug && !slug->empty()) {
        slugs.push_back(*slug);
      }
    }
  }
  std::sort(slugs.begin() + 1, slugs.end());
  slugs.erase(std::unique(slugs.begin(), slugs.end()), slugs.end());
  return slugs;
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
  const bool swap = from && from != browser && from->GetWindow() &&
                    from->GetWindow()->IsVisible();
  // Like switching spaces in place: the space takes the frame of the window
  // the user is in.
  if (swap) {
    ui::BaseWindow* source = from->GetWindow();
    ui::BaseWindow* target = browser->GetWindow();
    target->SetBounds(source->GetBounds());
    if (source->IsMaximized()) {
      target->Maximize();
    }
  }
  browser->GetTabStripModel()->ActivateTab(tab);
  // A space's window stays hidden until it is opened.
  browser->GetWindow()->Show();
  browser->GetWindow()->Activate();
  if (swap) {
    // One window at a time: the user's own is put away while the space is up,
    // and comes back with "Back to my window", when the agent gets control
    // back, or when the space closes.
    if (auto* registry = RegistryFor(entry)) {
      registry->SetUserWindow(entry.space.id, from);
    }
    from->GetWindow()->Hide();
  }
  return true;
}

// static
bool AgentSpacesModel::CanGoBack(BrowserWindowInterface* current) {
  AgentSpacesModel model{base::DoNothing()};
  for (const Entry& entry : model.GetEntries()) {
    auto* registry = RegistryFor(entry);
    if (registry && registry->GetSpaceWindow(entry.space.id) == current &&
        registry->HasUserWindow(entry.space.id)) {
      return true;
    }
  }
  return false;
}

// static
bool AgentSpacesModel::GoBack(BrowserWindowInterface* current) {
  AgentSpacesModel model{base::DoNothing()};
  for (const Entry& entry : model.GetEntries()) {
    auto* registry = RegistryFor(entry);
    if (registry && registry->GetSpaceWindow(entry.space.id) == current &&
        registry->RestoreUserWindow(entry.space.id)) {
      // The space goes on in the background.
      current->GetWindow()->Hide();
      return true;
    }
  }
  return false;
}

// static
void AgentSpacesModel::CreateUserSpace(BrowserWindowInterface* from,
                                       base::OnceCallback<void(bool)> done,
                                       const std::string& slug) {
  auto create = [](base::WeakPtr<BrowserWindowInterface> from,
                   base::OnceCallback<void(bool)> done, Profile* profile) {
    auto* registry =
        profile
            ? ai_chat::ExternalAgentTaskRegistryFactory::GetForProfile(profile)
            : nullptr;
    bool created = false;
    if (registry) {
      // The first "Space N" no space of this profile has taken.
      std::set<std::u16string> names;
      for (const auto& space : registry->GetSpaces()) {
        names.insert(space.name);
      }
      std::u16string name;
      for (size_t number = 1; name.empty() || names.contains(name); ++number) {
        name = l10n_util::GetStringFUTF16(IDS_AGENT_SPACE_NEW_NAME,
                                          base::NumberToString16(number));
      }
      const actor::TaskId id = registry->CreateUserSpace(name);
      created = !id.is_null();
      BrowserWindowInterface* space_window =
          id.is_null() ? nullptr : registry->GetSpaceWindow(id);
      if (space_window && from && from.get() != space_window &&
          from->GetWindow() && from->GetWindow()->IsVisible()) {
        // Take the place of the window the user is in, like opening a space.
        space_window->GetWindow()->SetBounds(from->GetWindow()->GetBounds());
        if (from->GetWindow()->IsMaximized()) {
          space_window->GetWindow()->Maximize();
        }
        space_window->GetWindow()->Activate();
        registry->SetUserWindow(id, from.get());
        from->GetWindow()->Hide();
      }
    }
    if (done) {
      std::move(done).Run(created);
    }
  };
  ai_chat::GetOrCreateAIChatAgentProfile(
      slug, base::BindOnce(create,
                           from ? from->GetWeakPtr()
                                : base::WeakPtr<BrowserWindowInterface>(),
                           std::move(done)));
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
