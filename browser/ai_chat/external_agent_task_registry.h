// Copyright (c) 2026 The Brave Authors. All rights reserved.
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this file,
// You can obtain one at https://mozilla.org/MPL/2.0/.

#ifndef BRAVE_BROWSER_AI_CHAT_EXTERNAL_AGENT_TASK_REGISTRY_H_
#define BRAVE_BROWSER_AI_CHAT_EXTERNAL_AGENT_TASK_REGISTRY_H_

#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "base/callback_list.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/timer/timer.h"
#include "base/unguessable_token.h"
#include "chrome/common/actor.mojom-forward.h"
#include "components/actor/core/task_id.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/tabs/public/tab_interface.h"
#include "url/origin.h"

class BrowserWindowInterface;
class GURL;
class Profile;

namespace actor {
class ActorKeyedService;
class ActorTask;
}  // namespace actor

namespace optimization_guide::proto {
class Actions;
}  // namespace optimization_guide::proto

namespace ai_chat {

// The owner token is browser-generated receiver state, never an RPC argument.
// All methods must be called on the UI thread.
class ExternalAgentTaskRegistry : public KeyedService {
 public:
  ExternalAgentTaskRegistry(Profile* profile,
                            actor::ActorKeyedService* actor_service);
  ~ExternalAgentTaskRegistry() override;
  void Shutdown() override;

  ExternalAgentTaskRegistry(const ExternalAgentTaskRegistry&) = delete;
  ExternalAgentTaskRegistry& operator=(const ExternalAgentTaskRegistry&) =
      delete;

  enum class SpaceState { kAgentControl, kUserControl, kUserOwned };
  // Why a space is the user's: they made it, or what ended the agent's part.
  enum class EndReason { kNone, kStopped, kFinished, kDisconnected };
  struct Space {
    actor::TaskId id;
    std::u16string name;
    url::Origin origin;
    SpaceState state;
    EndReason end_reason = EndReason::kNone;
    // Kept across restarts and left alone by "close all".
    bool pinned = false;
    std::vector<tabs::TabHandle> tabs;
    // Short description of what the agent is doing now; empty when unknown or
    // while the user is in control.
    std::u16string action_summary;
    // The external program that drives the space; empty for none.
    std::u16string client_label;
    // Non-empty while the agent has handed the space to the user and is
    // waiting for them (for example to log in): why, in the agent's words.
    std::u16string attention;
  };

  // The origin must come from an explicit browser-side user grant.
  // `client_label` names the external program driving the space; the UI shows
  // it so the user always knows who is in control.
  actor::TaskId CreateTask(const base::UnguessableToken& owner,
                           const url::Origin& granted_origin,
                           std::u16string name,
                           std::u16string client_label = std::u16string());
  // Browser UI only: this includes spaces belonging to every receiver.
  std::vector<Space> GetSpaces() const;
  base::CallbackListSubscription AddSpacesChangedCallback(
      base::RepeatingClosure callback);
  void CreateTab(const base::UnguessableToken& owner,
                 actor::TaskId task_id,
                 base::OnceCallback<void(tabs::TabHandle)> callback);
  bool Observe(const base::UnguessableToken& owner,
               actor::TaskId task_id,
               tabs::TabHandle tab,
               GURL* url,
               std::u16string* title);
  // Page actions run through the actor service, so Chromium's own actor UI
  // (magic cursor and its chip) reacts to them. All require the owner, a tab
  // of that task, and agent control; none can leave the granted origin.
  enum class ActionOutcome { kOk, kNotPermitted, kFailed };
  using ActionCallback = base::OnceCallback<void(ActionOutcome)>;
  // `url` must be http(s) and same-origin with the granted origin.
  void Navigate(const base::UnguessableToken& owner,
                actor::TaskId task_id,
                tabs::TabHandle tab,
                const GURL& url,
                ActionCallback callback);
  // Both need the tab to currently show the granted origin. Coordinates are
  // CSS pixels in the page viewport.
  void MoveMouse(const base::UnguessableToken& owner,
                 actor::TaskId task_id,
                 tabs::TabHandle tab,
                 int x,
                 int y,
                 ActionCallback callback);
  void Click(const base::UnguessableToken& owner,
             actor::TaskId task_id,
             tabs::TabHandle tab,
             int x,
             int y,
             ActionCallback callback);
  // Types `text` into the field at the coordinates (replacing what it holds),
  // then presses Enter when `press_enter`. The text is plain and short.
  static constexpr size_t kMaxTypedTextLength = 4096;
  void TypeText(const base::UnguessableToken& owner,
                actor::TaskId task_id,
                tabs::TabHandle tab,
                int x,
                int y,
                std::string text,
                bool press_enter,
                ActionCallback callback);
  // Scrolls the page under the coordinates by `distance` DIPs (1 to
  // kMaxScrollDistance) in the direction: "up", "down", "left" or "right".
  static constexpr int kMaxScrollDistance = 10000;
  void Scroll(const base::UnguessableToken& owner,
              actor::TaskId task_id,
              tabs::TabHandle tab,
              int x,
              int y,
              const std::string& direction,
              int distance,
              ActionCallback callback);
  // A PNG of what the tab shows, at most `max_width` pixels wide; empty when
  // it could not be captured. Works for a space whose window is hidden.
  // Like `ReadPage`, it needs the tab to show the granted origin, and what is
  // in it was drawn by the website.
  static constexpr int kMaxScreenshotWidth = 2000;
  using ScreenshotCallback = base::OnceCallback<void(std::vector<uint8_t>)>;
  void Screenshot(const base::UnguessableToken& owner,
                  actor::TaskId task_id,
                  tabs::TabHandle tab,
                  int max_width,
                  ScreenshotCallback callback);
  // What a page shows: its visible text and its links. Both were written by
  // the website; callers must treat them as untrusted data.
  struct PageRead {
    struct Link {
      std::string text;
      std::string href;
    };
    std::string text;
    std::vector<Link> links;
  };
  // Reads the tab's text and links. Needs the owner, a tab of that task,
  // agent control, and the tab showing the granted origin. The callback gets
  // nullopt when any of that fails (also if the page cannot be read).
  void ReadPage(const base::UnguessableToken& owner,
                actor::TaskId task_id,
                tabs::TabHandle tab,
                base::OnceCallback<void(std::optional<PageRead>)> callback);
  // Hands the space to the user and marks that the agent is waiting for them
  // ("needs attention"), with `reason` shown in the browser. The user hands it
  // back with the Return button. Rejected unless the agent is in control.
  static constexpr size_t kMaxAttentionLength = 120;
  bool RequestHandover(const base::UnguessableToken& owner,
                       actor::TaskId task_id,
                       std::u16string reason);
  // Ends every task of the owner. Their spaces stay up as the user's own until
  // the user closes them.
  void Disconnect(const base::UnguessableToken& owner);
  // Ends one of the owner's tasks. The space stays up as the user's own, with
  // its tabs, until they close it. False if the task isn't owned by `owner`.
  bool FinishTask(const base::UnguessableToken& owner, actor::TaskId task_id);
  // Lets the owning client label its current action (at most
  // kMaxActionSummaryLength characters). Rejected for other owners.
  static constexpr size_t kMaxActionSummaryLength = 120;
  bool SetActionSummary(const base::UnguessableToken& owner,
                        actor::TaskId task_id,
                        std::u16string summary);

  // A space the user makes themselves, like the "+" space in Ego: a window of
  // its own in this AI browsing profile, shown at once, with no agent. Returns
  // null if the window could not be opened.
  actor::TaskId CreateUserSpace(std::u16string name);

  // Trusted browser UI only. Opening a space swaps it in for the window the
  // user was in, so they see one window at a time: `user_window` is hidden
  // while the space is up and comes back when the space is stopped or closed,
  // or on RestoreUserWindow() (the user's choice: Back to my window).
  void SetUserWindow(actor::TaskId task_id,
                     BrowserWindowInterface* user_window);
  bool HasUserWindow(actor::TaskId task_id) const;
  // Shows the window the space replaced. False if there is none.
  bool RestoreUserWindow(actor::TaskId task_id);
  // The window holding the space's tabs, if any is still open.
  BrowserWindowInterface* GetSpaceWindow(actor::TaskId task_id) const;

  // Called only by trusted browser UI, never by an agent request.
  bool PauseForUser(actor::TaskId task_id);
  // Hands the space back to the agent. Refused only while a navigation of one
  // of its tabs is still waiting for its response (a redirect in flight); a
  // page that keeps loading subresources does not count. The user stays in the
  // space; nothing is hidden or restored.
  bool ResumeFromUser(actor::TaskId task_id);
  bool StopForUser(actor::TaskId task_id);
  // Ends the space for good: stops the agent if one is driving it, brings back
  // the user's window and closes the space's window with its tabs.
  bool CloseSpace(actor::TaskId task_id);
  // A pinned space comes back after a restart (its name and pages) and is left
  // alone by CloseUnpinned().
  bool SetPinned(actor::TaskId task_id, bool pinned);
  // Brings back the spaces pinned in an earlier run, as the user's own spaces
  // in background windows, after the profile has loaded. One that is already up
  // is not made again, so calling it twice is harmless.
  void RestorePinnedSpaces();
  // Closes every space that is not pinned. With `only_stopped`, those an agent
  // is still driving are left running.
  void CloseUnpinned(bool only_stopped);
  // List of {"name": string, "urls": [string]} kept in the profile's prefs.
  static constexpr char kPinnedSpacesPref[] =
      "brave.ai_chat.agent_pinned_spaces";
  static constexpr size_t kMaxSpaceNameLength = 80;
  // Renames the space; `name` is trimmed and must not be empty.
  bool RenameSpace(actor::TaskId task_id, std::u16string name);

 private:
  struct Task {
    base::UnguessableToken owner;
    url::Origin granted_origin;
    std::u16string name;
    std::set<tabs::TabHandle> tabs;
    unsigned int control_epoch = 0;
    std::u16string action_summary;
    std::u16string client_label;
    std::u16string attention;
    EndReason end_reason = EndReason::kNone;
    bool pinned = false;
    // The pages of a pinned space as last saved, kept for when its window is
    // closed: pinning outlives the window.
    std::vector<std::string> saved_pages;
    // The space's window, so that the space outlives its first tab.
    base::WeakPtr<BrowserWindowInterface> window;
    // The window the user was in when they opened this space (hidden while the
    // space is up), and the subscription that brings it back if the space's
    // window closes.
    base::WeakPtr<BrowserWindowInterface> user_window;
    base::CallbackListSubscription space_window_closed;
  };

  void OnSpaceWindowClosed(actor::TaskId task_id);
  // CreateUserSpace() with the pages the space opens with (a new tab when
  // empty), shown or kept hidden.
  actor::TaskId CreateUserSpaceWithPages(std::u16string name,
                                         const std::vector<GURL>& pages,
                                         bool show);
  // Takes the agent out of the space and leaves it to the user, or drops the
  // record if there is no window left to keep.
  void ReleaseToUser(actor::TaskId task_id, EndReason reason);
  // Writes the pinned spaces (name and page addresses) to the profile.
  void SavePinned();
  void SavePinnedSoon();
  // The window holding the space's tabs, if any is still open.
  BrowserWindowInterface* SpaceWindow(actor::TaskId task_id) const;
  actor::ActorTask* GetOwnedActiveTask(const base::UnguessableToken& owner,
                                       actor::TaskId task_id);
  bool OwnsTab(const base::UnguessableToken& owner,
               actor::TaskId task_id,
               tabs::TabHandle tab);
  void OnTaskStateChanged(actor::ActorTask& task);
  // Whether `tab` of the owner's task currently shows the granted origin.
  bool ShowsGrantedOrigin(actor::TaskId task_id, tabs::TabHandle tab) const;
  void PerformAction(actor::TaskId task_id,
                     optimization_guide::proto::Actions actions,
                     ActionCallback callback);
  void OnTabAdded(base::UnguessableToken owner,
                  actor::TaskId task_id,
                  tabs::TabHandle tab,
                  unsigned int control_epoch,
                  base::OnceCallback<void(tabs::TabHandle)> callback,
                  actor::mojom::ActionResultPtr result);

  raw_ptr<Profile> profile_;
  raw_ptr<actor::ActorKeyedService> actor_service_;
  std::map<actor::TaskId, Task> tasks_;
  base::RepeatingCallbackList<void()> spaces_changed_callbacks_;
  base::CallbackListSubscription state_changed_subscription_;
  // Re-saves the pinned spaces' pages while any is pinned: navigation does not
  // tell the registry, and the windows are gone by the time the profile shuts
  // down.
  base::RepeatingTimer pinned_save_timer_;
  base::WeakPtrFactory<ExternalAgentTaskRegistry> weak_ptr_factory_{this};
};

}  // namespace ai_chat

#endif  // BRAVE_BROWSER_AI_CHAT_EXTERNAL_AGENT_TASK_REGISTRY_H_
