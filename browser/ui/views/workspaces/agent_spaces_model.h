/* Copyright (c) 2026 The Brave Authors. All rights reserved.
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this file,
 * You can obtain one at https://mozilla.org/MPL/2.0/. */

#ifndef BRAVE_BROWSER_UI_VIEWS_WORKSPACES_AGENT_SPACES_MODEL_H_
#define BRAVE_BROWSER_UI_VIEWS_WORKSPACES_AGENT_SPACES_MODEL_H_

#include "brave/components/ai_chat/core/common/buildflags/buildflags.h"

#if BUILDFLAG(ENABLE_BRAVE_AI_CHAT_AGENT_PROFILE)
#include <map>
#include <string>
#include <vector>

#include "base/callback_list.h"
#include "base/files/file_path.h"
#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "brave/browser/ai_chat/external_agent_task_registry.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/profiles/profile_manager_observer.h"
#include "ui/color/color_variant.h"

class BrowserWindowInterface;
class Profile;

namespace workspaces {

// Every agent space of every isolated AI browsing profile that is loaded: the
// default profile and any named ones. Notifies when any of them changes, and
// follows profiles as they load.
class AgentSpacesModel : public ProfileManagerObserver {
 public:
  struct Entry {
    // The profile the space lives in; empty slug for the default one.
    base::FilePath profile_path;
    std::string slug;
    base::WeakPtr<Profile> profile;
    ai_chat::ExternalAgentTaskRegistry::Space space;

    // "AI browsing" for the default profile, else the slug.
    std::u16string ProfileLabel() const;
    bool IsDefaultProfile() const { return slug.empty(); }
    // The agent handed the space to the user and is waiting for them.
    bool NeedsAttention() const { return !space.attention.empty(); }
    // What is happening: the action the program reports while it works, else
    // the generic status.
    std::u16string StatusText() const;
    // StatusText(), then who controls the space and the profile it lives in
    // when that is not the default one.
    std::u16string Subtitle() const;
    // The state's colour: the user's configured accent while live, grey once
    // stopped.
    ui::ColorVariant StatusColor() const;
  };

  explicit AgentSpacesModel(base::RepeatingClosure on_changed);
  AgentSpacesModel(const AgentSpacesModel&) = delete;
  AgentSpacesModel& operator=(const AgentSpacesModel&) = delete;
  ~AgentSpacesModel() override;

  // Default profile first, then by profile name; each profile's spaces in
  // creation order.
  std::vector<Entry> GetEntries() const;

  // Trusted browser UI actions on one entry. False when the profile or task is
  // gone, or the actor refused.
  static bool Pause(const Entry& entry);
  static bool Resume(const Entry& entry);
  static bool Stop(const Entry& entry);
  // Ends the space and closes its window; the user's own window comes back.
  static bool Close(const Entry& entry);
  static bool Rename(const Entry& entry, std::u16string name);
  // A pinned space comes back after a restart and is left alone by
  // CloseUnpinned().
  static bool SetPinned(const Entry& entry, bool pinned);
  // Closes every unpinned space of every profile; with `only_stopped`, those
  // an agent is still driving stay.
  static void CloseUnpinned(bool only_stopped);
  // Settings of AI browsing. Whether programs may use it is kept by the
  // default AI browsing profile; the overlay settings apply to every profile.
  static bool BridgeEnabled();
  static void SetBridgeEnabled(bool enabled);
  static bool OverlayGlowEnabled();
  static void SetOverlayGlowEnabled(bool enabled);
  static bool OverlayDotsEnabled();
  static void SetOverlayDotsEnabled(bool enabled);
  // The glow colour presets (none of them blue), by index.
  static size_t OverlayPresetCount();
  static std::u16string OverlayPresetName(size_t preset);
  static size_t OverlayPreset();
  static void SetOverlayPreset(size_t preset);
  // How many spaces CloseUnpinned() would close, and how many of those an
  // agent is still driving.
  static size_t CountUnpinned(bool only_stopped);
  static size_t CountUnpinnedAgentDriven();
  // The AI browsing profiles a new space can live in: "" for the default one,
  // then the named ones alphabetically.
  static std::vector<std::string> ProfileSlugs();
  // Opens the space like switching spaces in place: its window takes the
  // frame (and maximised state) of `from`, the window the user is in, and comes
  // to the front; the window left behind stays open. With no `from` the window
  // just comes to the front where it is. False when the space has no tab yet.
  static bool Activate(const Entry& entry, BrowserWindowInterface* from);
  // Opens the space as a separate window next to `from` instead of in its
  // place.
  static bool OpenInNewWindow(const Entry& entry, BrowserWindowInterface* from);
  static constexpr int kNewWindowOffset = 40;

  // Opening a space puts the user's own window away; this is the way back to
  // it. CanGoBack: `current` is a space's window that replaced one. GoBack
  // shows that window again and puts `current` away (the space goes on in the
  // background).
  static bool CanGoBack(BrowserWindowInterface* current);
  static bool GoBack(BrowserWindowInterface* current);

  // Makes a space of the user's own in the default AI browsing profile, like
  // the "+" space in Ego: a new window, taking the place of `from`. `done`
  // runs when it is up, with false if it could not be made.
  // `slug` picks the AI browsing profile ("" for the default one).
  static void CreateUserSpace(BrowserWindowInterface* from,
                              base::OnceCallback<void(bool)> done,
                              const std::string& slug = std::string());

  // Who may use AI browsing. Access belongs to external programs, not sites:
  // an allowed program opens spaces without asking, except on sites the user
  // marked "ask every time". These read and change that, in the default AI
  // browsing profile that hosts the bridge; they do nothing when it is not
  // loaded.
  static std::vector<std::string> AllowedClients();
  // Also ends the program's running spaces.
  static void RevokeClient(const std::string& client);
  static std::vector<std::string> AlwaysAskOrigins();
  static bool IsAlwaysAsk(const Entry& entry);
  static void SetAlwaysAsk(const Entry& entry, bool ask);
  static void StopAskingFor(const std::string& origin);

  // ProfileManagerObserver:
  void OnProfileAdded(Profile* profile) override;

 private:
  void Resubscribe();
  static ai_chat::ExternalAgentTaskRegistry* RegistryFor(const Entry& entry);

  base::RepeatingClosure on_changed_;
  std::map<base::FilePath, base::CallbackListSubscription> subscriptions_;
  base::ScopedObservation<ProfileManager, ProfileManagerObserver>
      profile_manager_observation_{this};
  base::WeakPtrFactory<AgentSpacesModel> weak_factory_{this};
};

}  // namespace workspaces
#endif  // BUILDFLAG(ENABLE_BRAVE_AI_CHAT_AGENT_PROFILE)

#endif  // BRAVE_BROWSER_UI_VIEWS_WORKSPACES_AGENT_SPACES_MODEL_H_
