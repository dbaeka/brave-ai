// Copyright (c) 2026 The Brave Authors. All rights reserved.
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this file,
// You can obtain one at https://mozilla.org/MPL/2.0/.

#ifndef BRAVE_BROWSER_AI_CHAT_EXTERNAL_AGENT_TASK_REGISTRY_H_
#define BRAVE_BROWSER_AI_CHAT_EXTERNAL_AGENT_TASK_REGISTRY_H_

#include <map>
#include <set>
#include <string>
#include <vector>

#include "base/callback_list.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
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
  struct Space {
    actor::TaskId id;
    std::u16string name;
    url::Origin origin;
    SpaceState state;
    std::vector<tabs::TabHandle> tabs;
    // Short description of what the agent is doing now; empty when unknown or
    // while the user is in control.
    std::u16string action_summary;
    // The external program that drives the space; empty for none.
    std::u16string client_label;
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
  void Disconnect(const base::UnguessableToken& owner);
  // Ends one of the owner's tasks and removes its space; the tabs stay open as
  // ordinary tabs. False if the task isn't owned by `owner`.
  bool FinishTask(const base::UnguessableToken& owner, actor::TaskId task_id);
  // Lets the owning client label its current action (at most
  // kMaxActionSummaryLength characters). Rejected for other owners.
  static constexpr size_t kMaxActionSummaryLength = 120;
  bool SetActionSummary(const base::UnguessableToken& owner,
                        actor::TaskId task_id,
                        std::u16string summary);

  // Called only by trusted browser UI, never by an agent request.
  bool PauseForUser(actor::TaskId task_id);
  bool ResumeFromUser(actor::TaskId task_id);
  bool StopForUser(actor::TaskId task_id);

 private:
  struct Task {
    base::UnguessableToken owner;
    url::Origin granted_origin;
    std::u16string name;
    std::set<tabs::TabHandle> tabs;
    unsigned int control_epoch = 0;
    std::u16string action_summary;
    std::u16string client_label;
  };

  // Puts `window` behind every other browser window, so a space opened in the
  // background never covers the window the user is in.
  static void StackBehindAll(BrowserWindowInterface* window);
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
  base::WeakPtrFactory<ExternalAgentTaskRegistry> weak_ptr_factory_{this};
};

}  // namespace ai_chat

#endif  // BRAVE_BROWSER_AI_CHAT_EXTERNAL_AGENT_TASK_REGISTRY_H_
