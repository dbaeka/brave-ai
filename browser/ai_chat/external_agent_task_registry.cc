// Copyright (c) 2026 The Brave Authors. All rights reserved.
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this file,
// You can obtain one at https://mozilla.org/MPL/2.0/.

#include "brave/browser/ai_chat/external_agent_task_registry.h"

#include <optional>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/functional/bind.h"
#include "brave/browser/ai_chat/ai_chat_enterprise_policy_checker.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/ui/navigator/browser_navigator.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/common/actor/action_result.h"
#include "components/actor/core/task_source_info.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "mojo/public/cpp/bindings/callback_helpers.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"
#include "url/url_constants.h"

namespace ai_chat {

ExternalAgentTaskRegistry::ExternalAgentTaskRegistry(
    Profile* profile,
    actor::ActorKeyedService* actor_service)
    : profile_(profile), actor_service_(actor_service) {
  CHECK(profile_);
  CHECK(actor_service_);
  CHECK_EQ(profile_, actor_service_->GetProfile());
  state_changed_subscription_ = actor_service_->AddTaskStateChangedCallback(
      base::BindRepeating(&ExternalAgentTaskRegistry::OnTaskStateChanged,
                          base::Unretained(this)));
}

ExternalAgentTaskRegistry::~ExternalAgentTaskRegistry() {
  Shutdown();
}

void ExternalAgentTaskRegistry::Shutdown() {
  if (!actor_service_) {
    return;
  }
  weak_ptr_factory_.InvalidateWeakPtrs();
  state_changed_subscription_ = {};
  while (!tasks_.empty()) {
    actor::TaskId id = tasks_.begin()->first;
    tasks_.erase(tasks_.begin());
    actor_service_->StopTask(id,
                             actor::ActorTask::StoppedReason::kTaskComplete);
  }
  actor_service_ = nullptr;
  profile_ = nullptr;
}

actor::TaskId ExternalAgentTaskRegistry::CreateTask(
    const base::UnguessableToken& owner,
    const url::Origin& granted_origin,
    std::u16string name) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  if (owner.is_empty() || granted_origin.opaque() || name.empty() ||
      name.size() > 4096) {
    return actor::TaskId();
  }
  actor::TaskId id = actor_service_->CreateTask(
      actor::TaskSourceInfo(actor::TaskSourceInfo::Client::kExperimentalActor,
                            /*id=*/std::nullopt),
      AIChatEnterprisePolicyChecker::NoEnterprisePolicyChecker());
  tasks_.emplace(id, Task{.owner = owner,
                          .granted_origin = granted_origin,
                          .name = std::move(name)});
  spaces_changed_callbacks_.Notify();
  return id;
}

std::vector<ExternalAgentTaskRegistry::Space>
ExternalAgentTaskRegistry::GetSpaces() const {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  std::vector<Space> spaces;
  for (const auto& [id, task] : tasks_) {
    SpaceState state = SpaceState::kUserOwned;
    if (!task.owner.is_empty()) {
      actor::ActorTask* actor_task = actor_service_->GetTask(id);
      if (!actor_task) {
        continue;
      }
      state = actor_task->IsUnderUserControl() ? SpaceState::kUserControl
                                               : SpaceState::kAgentControl;
    }
    Space space{.id = id,
                .name = task.name,
                .origin = task.granted_origin,
                .state = state};
    if (state == SpaceState::kAgentControl) {
      space.action_summary = task.action_summary;
    }
    for (tabs::TabHandle tab : task.tabs) {
      if (tab.Get()) {
        space.tabs.push_back(tab);
      }
    }
    spaces.push_back(std::move(space));
  }
  return spaces;
}

base::CallbackListSubscription
ExternalAgentTaskRegistry::AddSpacesChangedCallback(
    base::RepeatingClosure callback) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  return spaces_changed_callbacks_.Add(std::move(callback));
}

actor::ActorTask* ExternalAgentTaskRegistry::GetOwnedActiveTask(
    const base::UnguessableToken& owner,
    actor::TaskId task_id) {
  auto it = tasks_.find(task_id);
  if (owner.is_empty() || it == tasks_.end() || it->second.owner != owner) {
    return nullptr;
  }
  actor::ActorTask* task = actor_service_->GetTask(task_id);
  return task && task->IsUnderActorControl() ? task : nullptr;
}

bool ExternalAgentTaskRegistry::OwnsTab(const base::UnguessableToken& owner,
                                        actor::TaskId task_id,
                                        tabs::TabHandle tab) {
  actor::ActorTask* task = GetOwnedActiveTask(owner, task_id);
  if (!task || !tab.Get() || !tasks_.at(task_id).tabs.contains(tab) ||
      !task->HasTab(tab)) {
    return false;
  }
  // An Actor surface can be attached to multiple tasks; reject shared tabs.
  for (const auto& [other_id, other_task] : actor_service_->GetActiveTasks()) {
    if (other_id != task_id && other_task->HasTab(tab)) {
      return false;
    }
  }
  return true;
}

void ExternalAgentTaskRegistry::CreateTab(
    const base::UnguessableToken& owner,
    actor::TaskId task_id,
    base::OnceCallback<void(tabs::TabHandle)> callback) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  actor::ActorTask* task = GetOwnedActiveTask(owner, task_id);
  if (!task) {
    std::move(callback).Run(tabs::TabHandle());
    return;
  }
  unsigned int epoch = tasks_.at(task_id).control_epoch;
  NavigateParams params(profile_, GURL(url::kAboutBlankURL),
                        ui::PAGE_TRANSITION_FROM_API);
  params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  ::Navigate(&params);
  content::WebContents* contents = params.navigated_or_inserted_contents;
  auto* tab =
      contents ? tabs::TabInterface::GetFromContents(contents) : nullptr;
  if (!tab || !GetOwnedActiveTask(owner, task_id) ||
      tasks_.at(task_id).control_epoch != epoch) {
    std::move(callback).Run(tabs::TabHandle());
    return;
  }
  tabs::TabHandle handle = tab->GetHandle();
  tasks_.at(task_id).tabs.insert(handle);
  spaces_changed_callbacks_.Notify();
  // The Actor drops its AddTab reply if the task is stopped (for example by
  // the user) before it is delivered. Always answer the caller; the tab stays
  // in the space for the user.
  task->AddTab(handle, /*stop_task_on_detach=*/true,
               base::BindOnce(&ExternalAgentTaskRegistry::OnTabAdded,
                              weak_ptr_factory_.GetWeakPtr(), owner, task_id,
                              handle, epoch,
                              mojo::WrapCallbackWithDefaultInvokeIfNotRun(
                                  std::move(callback), tabs::TabHandle())));
}

void ExternalAgentTaskRegistry::OnTabAdded(
    base::UnguessableToken owner,
    actor::TaskId task_id,
    tabs::TabHandle tab,
    unsigned int control_epoch,
    base::OnceCallback<void(tabs::TabHandle)> callback,
    actor::mojom::ActionResultPtr result) {
  actor::ActorTask* task = GetOwnedActiveTask(owner, task_id);
  if (!task || tasks_.at(task_id).control_epoch != control_epoch || !result ||
      !actor::IsOk(result->code) || !tab.Get() || !task->HasTab(tab)) {
    auto it = tasks_.find(task_id);
    if (it != tasks_.end() && !it->second.owner.is_empty()) {
      it->second.tabs.erase(tab);
    }
    if (auto* current_task = actor_service_->GetTask(task_id);
        current_task && tab.Get() && current_task->HasTab(tab)) {
      current_task->RemoveTab(tab);
    }
    spaces_changed_callbacks_.Notify();
    std::move(callback).Run(tabs::TabHandle());
    return;
  }
  if (!OwnsTab(owner, task_id, tab)) {
    tasks_.at(task_id).tabs.erase(tab);
    task->RemoveTab(tab);
    std::move(callback).Run(tabs::TabHandle());
    return;
  }
  std::move(callback).Run(tab);
}

bool ExternalAgentTaskRegistry::Observe(const base::UnguessableToken& owner,
                                        actor::TaskId task_id,
                                        tabs::TabHandle tab,
                                        GURL* url,
                                        std::u16string* title) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  if (!OwnsTab(owner, task_id, tab)) {
    return false;
  }
  content::WebContents* contents = tab.Get()->GetContents();
  if (!contents || !contents->GetPrimaryMainFrame()) {
    return false;
  }
  const url::Origin& granted_origin = tasks_.at(task_id).granted_origin;
  if (!granted_origin.IsSameOriginWith(contents->GetLastCommittedURL()) ||
      !granted_origin.IsSameOriginWith(
          contents->GetPrimaryMainFrame()->GetLastCommittedOrigin())) {
    return false;
  }
  *url = contents->GetLastCommittedURL();
  *title = contents->GetTitle();
  return true;
}

void ExternalAgentTaskRegistry::Disconnect(
    const base::UnguessableToken& owner) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  if (owner.is_empty()) {
    return;
  }
  std::vector<actor::TaskId> stopped_tasks;
  for (auto it = tasks_.begin(); it != tasks_.end();) {
    if (it->second.owner != owner) {
      ++it;
      continue;
    }
    stopped_tasks.push_back(it->first);
    it = tasks_.erase(it);
  }
  for (actor::TaskId id : stopped_tasks) {
    actor_service_->StopTask(id,
                             actor::ActorTask::StoppedReason::kTaskComplete);
  }
  spaces_changed_callbacks_.Notify();
}

bool ExternalAgentTaskRegistry::FinishTask(const base::UnguessableToken& owner,
                                           actor::TaskId task_id) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  auto it = tasks_.find(task_id);
  if (owner.is_empty() || it == tasks_.end() || it->second.owner != owner) {
    return false;
  }
  tasks_.erase(it);
  actor_service_->StopTask(task_id,
                           actor::ActorTask::StoppedReason::kTaskComplete);
  spaces_changed_callbacks_.Notify();
  return true;
}

bool ExternalAgentTaskRegistry::SetActionSummary(
    const base::UnguessableToken& owner,
    actor::TaskId task_id,
    std::u16string summary) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  auto it = tasks_.find(task_id);
  if (owner.is_empty() || it == tasks_.end() || it->second.owner != owner ||
      summary.size() > kMaxActionSummaryLength) {
    return false;
  }
  it->second.action_summary = std::move(summary);
  spaces_changed_callbacks_.Notify();
  return true;
}

bool ExternalAgentTaskRegistry::PauseForUser(actor::TaskId task_id) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  if (!tasks_.contains(task_id)) {
    return false;
  }
  actor::ActorTask* task = actor_service_->GetTask(task_id);
  if (!task || !task->IsUnderActorControl()) {
    return false;
  }
  ++tasks_.at(task_id).control_epoch;
  task->Pause(/*from_actor=*/false);
  return true;
}

bool ExternalAgentTaskRegistry::ResumeFromUser(actor::TaskId task_id) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  if (!tasks_.contains(task_id)) {
    return false;
  }
  actor::ActorTask* task = actor_service_->GetTask(task_id);
  if (!task || !task->IsUnderUserControl()) {
    return false;
  }
  task->Resume();
  task = actor_service_->GetTask(task_id);
  return task && task->IsUnderActorControl();
}

bool ExternalAgentTaskRegistry::StopForUser(actor::TaskId task_id) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  auto it = tasks_.find(task_id);
  if (it == tasks_.end() || it->second.owner.is_empty() ||
      !actor_service_->GetTask(task_id)) {
    return false;
  }
  it->second.owner = base::UnguessableToken();
  ++it->second.control_epoch;
  actor_service_->StopTask(task_id,
                           actor::ActorTask::StoppedReason::kStoppedByUser);
  return true;
}

void ExternalAgentTaskRegistry::OnTaskStateChanged(actor::ActorTask& task) {
  auto it = tasks_.find(task.id());
  if (it == tasks_.end()) {
    return;
  }
  spaces_changed_callbacks_.Notify();
  if (task.IsCompleted()) {
    if (task.stopped_reason() ==
        actor::ActorTask::StoppedReason::kStoppedByUser) {
      it->second.owner = base::UnguessableToken();
      ++it->second.control_epoch;
    } else {
      tasks_.erase(it);
    }
  } else if (task.IsUnderUserControl()) {
    ++it->second.control_epoch;
  }
}

}  // namespace ai_chat
