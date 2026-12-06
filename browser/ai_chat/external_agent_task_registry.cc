// Copyright (c) 2026 The Brave Authors. All rights reserved.
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this file,
// You can obtain one at https://mozilla.org/MPL/2.0/.

#include "brave/browser/ai_chat/external_agent_task_registry.h"

#include <algorithm>
#include <optional>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/json/json_reader.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/time/time.h"
#include "base/values.h"
#include "brave/browser/ai_chat/ai_chat_enterprise_policy_checker.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_proto_conversion.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/actor_task_metadata.h"
#include "chrome/browser/actor/tab_observation_strategy.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/navigator/browser_navigator.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/common/actor/action_result.h"
#include "chrome/common/chrome_isolated_world_ids.h"
#include "chrome/common/webui_url_constants.h"
#include "components/actor/core/task_source_info.h"
#include "components/optimization_guide/proto/features/actions_data.pb.h"
#include "components/prefs/pref_service.h"
#include "components/viz/common/frame_sinks/copy_output_result.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "mojo/public/cpp/bindings/callback_helpers.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/base/base_window.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"
#include "ui/gfx/codec/png_codec.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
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
  pinned_save_timer_.Stop();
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
    std::u16string name,
    std::u16string client_label) {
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
                          .name = std::move(name),
                          .client_label = std::move(client_label)});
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
                .state = state,
                .end_reason = task.end_reason,
                .pinned = task.pinned,
                .client_label = task.client_label};
    if (state == SpaceState::kAgentControl) {
      space.action_summary = task.action_summary;
    } else if (state == SpaceState::kUserControl) {
      space.attention = task.attention;
    }
    for (tabs::TabHandle tab : task.tabs) {
      if (tab.Get()) {
        space.tabs.push_back(tab);
      }
    }
    if (task.owner.is_empty()) {
      // A space the user owns follows its window: every tab in it counts, and
      // it is gone once the window is.
      BrowserWindowInterface* window = SpaceWindow(id);
      if (!window) {
        continue;
      }
      space.tabs.clear();
      TabStripModel* strip = window->GetTabStripModel();
      for (int i = 0; i < strip->count(); ++i) {
        space.tabs.push_back(strip->GetTabAtIndex(i)->GetHandle());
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
  // A space is a window of its own: its first tab opens that window, in the
  // background so the user's own browsing is not interrupted, and later tabs
  // join it.
  tabs::TabInterface* tab = nullptr;
  if (BrowserWindowInterface* space_window = SpaceWindow(task_id)) {
    // A background tab with no window action: opening a foreground tab would
    // show the window.
    NavigateParams params(space_window, GURL(url::kAboutBlankURL),
                          ui::PAGE_TRANSITION_FROM_API);
    params.disposition = ui::mojom::WindowOpenDisposition::kNewBackgroundTab;
    params.window_action = NavigateParams::WindowAction::kNoAction;
    ::Navigate(&params);
    content::WebContents* contents = params.navigated_or_inserted_contents;
    tab = contents ? tabs::TabInterface::GetFromContents(contents) : nullptr;
  } else {
    NavigateParams params(profile_, GURL(url::kAboutBlankURL),
                          ui::PAGE_TRANSITION_FROM_API);
    params.disposition = ui::mojom::WindowOpenDisposition::kNewWindow;
    // A space lives in a window of its own that is never shown until the
    // user opens it (from the Spaces menu or overview, or when the agent
    // needs them): it works in the background and does not interrupt them.
    params.window_action = NavigateParams::WindowAction::kNoAction;
    ::Navigate(&params);
    content::WebContents* contents = params.navigated_or_inserted_contents;
    tab = contents ? tabs::TabInterface::GetFromContents(contents) : nullptr;
    // Whatever the platform did on creation, the window stays out of sight.
    if (tab && tab->GetBrowserWindowInterface()) {
      tab->GetBrowserWindowInterface()->GetWindow()->Hide();
    }
  }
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

namespace {

// Visible text and links of the page, as JSON. Read-only: it changes nothing
// in the page. Caps keep the answer small.
constexpr char16_t kReadPageScript[] =
    u"(function(){"
    u"var t=document.body?document.body.innerText:'';"
    u"var l=[];var a=document.querySelectorAll('a[href]');"
    u"for(var i=0;i<a.length&&l.length<200;i++){"
    u"var h=a[i].href;if(!/^https?:/i.test(h))continue;"
    u"l.push({text:(a[i].innerText||a[i].getAttribute('aria-label')||'')"
    u".trim().slice(0,120),href:h.slice(0,2048)});}"
    u"return JSON.stringify({text:t.slice(0,40000),links:l});})()";

std::optional<ExternalAgentTaskRegistry::PageRead> ParsePageRead(
    base::Value value) {
  const std::string* json = value.GetIfString();
  if (!json) {
    return std::nullopt;
  }
  std::optional<base::Value> parsed =
      base::JSONReader::Read(*json, base::JSON_PARSE_RFC);
  if (!parsed || !parsed->is_dict()) {
    return std::nullopt;
  }
  const base::DictValue& dict = parsed->GetDict();
  ExternalAgentTaskRegistry::PageRead page;
  if (const std::string* text = dict.FindString("text")) {
    page.text = *text;
  }
  if (const base::ListValue* links = dict.FindList("links")) {
    for (const base::Value& entry : *links) {
      const base::DictValue* link = entry.GetIfDict();
      const std::string* text = link ? link->FindString("text") : nullptr;
      const std::string* href = link ? link->FindString("href") : nullptr;
      if (text && href) {
        page.links.push_back({*text, *href});
      }
    }
  }
  return page;
}

}  // namespace

void ExternalAgentTaskRegistry::ReadPage(
    const base::UnguessableToken& owner,
    actor::TaskId task_id,
    tabs::TabHandle tab,
    base::OnceCallback<void(std::optional<PageRead>)> callback) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  if (!OwnsTab(owner, task_id, tab) || !ShowsGrantedOrigin(task_id, tab)) {
    std::move(callback).Run(std::nullopt);
    return;
  }
  content::RenderFrameHost* frame =
      tab.Get()->GetContents()->GetPrimaryMainFrame();
  if (!frame->IsRenderFrameLive()) {
    std::move(callback).Run(std::nullopt);
    return;
  }
  // The page's own scripts cannot see or alter this isolated world.
  frame->ExecuteJavaScriptInIsolatedWorld(
      kReadPageScript,
      base::BindOnce(
          [](base::OnceCallback<void(std::optional<PageRead>)> callback,
             base::Value value) {
            std::move(callback).Run(ParsePageRead(std::move(value)));
          },
          mojo::WrapCallbackWithDefaultInvokeIfNotRun(std::move(callback),
                                                      std::nullopt)),
      ISOLATED_WORLD_ID_CHROME_INTERNAL);
}

bool ExternalAgentTaskRegistry::RequestHandover(
    const base::UnguessableToken& owner,
    actor::TaskId task_id,
    std::u16string reason) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  auto it = tasks_.find(task_id);
  if (owner.is_empty() || it == tasks_.end() || it->second.owner != owner ||
      reason.empty() || reason.size() > kMaxAttentionLength) {
    return false;
  }
  actor::ActorTask* task = actor_service_->GetTask(task_id);
  if (!task || !task->IsUnderActorControl()) {
    return false;
  }
  // Marked first so observers that react to the pause already see why.
  it->second.attention = std::move(reason);
  ++it->second.control_epoch;
  task->Pause(/*from_actor=*/true);
  spaces_changed_callbacks_.Notify();
  return true;
}

actor::TaskId ExternalAgentTaskRegistry::CreateUserSpace(std::u16string name) {
  return CreateUserSpaceWithPages(std::move(name), {}, /*show=*/true);
}

actor::TaskId ExternalAgentTaskRegistry::CreateUserSpaceWithPages(
    std::u16string name,
    const std::vector<GURL>& pages,
    bool show) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  if (name.empty() || name.size() > kMaxSpaceNameLength) {
    return actor::TaskId();
  }
  // Same record as a space the user took from an agent and stopped: no owner,
  // so no program can act in it. The id only has to be unique.
  actor::TaskId id = actor_service_->CreateTask(
      actor::TaskSourceInfo(actor::TaskSourceInfo::Client::kExperimentalActor,
                            /*id=*/std::nullopt),
      AIChatEnterprisePolicyChecker::NoEnterprisePolicyChecker());
  const GURL first =
      pages.empty() ? GURL(chrome::kChromeUINewTabURL) : pages.front();
  NavigateParams params(profile_, first, ui::PAGE_TRANSITION_AUTO_TOPLEVEL);
  params.disposition = ui::mojom::WindowOpenDisposition::kNewWindow;
  params.window_action = show ? NavigateParams::WindowAction::kShowWindow
                              : NavigateParams::WindowAction::kNoAction;
  ::Navigate(&params);
  content::WebContents* contents = params.navigated_or_inserted_contents;
  tabs::TabInterface* tab =
      contents ? tabs::TabInterface::GetFromContents(contents) : nullptr;
  if (!tab) {
    actor_service_->StopTask(id,
                             actor::ActorTask::StoppedReason::kTaskComplete);
    return actor::TaskId();
  }
  BrowserWindowInterface* window = tab->GetBrowserWindowInterface();
  Task task;
  task.granted_origin = url::Origin();
  task.name = std::move(name);
  task.tabs.insert(tab->GetHandle());
  if (window) {
    task.window = window->GetWeakPtr();
  }
  tasks_.emplace(id, std::move(task));
  actor_service_->StopTask(id, actor::ActorTask::StoppedReason::kStoppedByUser);
  // The rest of the pages, in the background of that window.
  for (size_t i = 1; window && i < pages.size(); ++i) {
    NavigateParams more(window, pages[i], ui::PAGE_TRANSITION_AUTO_TOPLEVEL);
    more.disposition = ui::mojom::WindowOpenDisposition::kNewBackgroundTab;
    more.window_action = NavigateParams::WindowAction::kNoAction;
    ::Navigate(&more);
  }
  if (!show && window) {
    window->GetWindow()->Hide();
  }
  spaces_changed_callbacks_.Notify();
  return id;
}

void ExternalAgentTaskRegistry::SetUserWindow(
    actor::TaskId task_id,
    BrowserWindowInterface* user_window) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  auto it = tasks_.find(task_id);
  BrowserWindowInterface* space_window =
      it == tasks_.end() ? nullptr : SpaceWindow(task_id);
  if (!space_window || !user_window || user_window == space_window) {
    return;
  }
  it->second.user_window = user_window->GetWeakPtr();
  // If the space's window is closed while it replaces the user's, the user's
  // window must come back, or they would be left with none.
  it->second.space_window_closed =
      space_window->RegisterBrowserDidClose(base::BindRepeating(
          [](base::WeakPtr<ExternalAgentTaskRegistry> registry,
             actor::TaskId task_id, BrowserWindowInterface*) {
            if (registry) {
              registry->OnSpaceWindowClosed(task_id);
            }
          },
          weak_ptr_factory_.GetWeakPtr(), task_id));
}

bool ExternalAgentTaskRegistry::HasUserWindow(actor::TaskId task_id) const {
  auto it = tasks_.find(task_id);
  return it != tasks_.end() && it->second.user_window;
}

bool ExternalAgentTaskRegistry::RestoreUserWindow(actor::TaskId task_id) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  auto it = tasks_.find(task_id);
  if (it == tasks_.end()) {
    return false;
  }
  base::WeakPtr<BrowserWindowInterface> window =
      std::move(it->second.user_window);
  it->second.user_window.reset();
  it->second.space_window_closed = {};
  if (!window) {
    return false;
  }
  window->GetWindow()->Show();
  return true;
}

void ExternalAgentTaskRegistry::OnSpaceWindowClosed(actor::TaskId task_id) {
  RestoreUserWindow(task_id);
  spaces_changed_callbacks_.Notify();
}

BrowserWindowInterface* ExternalAgentTaskRegistry::GetSpaceWindow(
    actor::TaskId task_id) const {
  return tasks_.contains(task_id) ? SpaceWindow(task_id) : nullptr;
}

BrowserWindowInterface* ExternalAgentTaskRegistry::SpaceWindow(
    actor::TaskId task_id) const {
  const Task& task = tasks_.at(task_id);
  for (const tabs::TabHandle& handle : task.tabs) {
    if (tabs::TabInterface* tab = handle.Get()) {
      if (BrowserWindowInterface* window = tab->GetBrowserWindowInterface()) {
        return window;
      }
    }
  }
  // The tab the space started with may be gone while its window, with the
  // user's other tabs, is not.
  return task.window.get();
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

bool ExternalAgentTaskRegistry::ShowsGrantedOrigin(actor::TaskId task_id,
                                                   tabs::TabHandle tab) const {
  content::WebContents* contents =
      tab.Get() ? tab.Get()->GetContents() : nullptr;
  if (!contents || !contents->GetPrimaryMainFrame()) {
    return false;
  }
  const url::Origin& granted_origin = tasks_.at(task_id).granted_origin;
  return granted_origin.IsSameOriginWith(contents->GetLastCommittedURL()) &&
         granted_origin.IsSameOriginWith(
             contents->GetPrimaryMainFrame()->GetLastCommittedOrigin());
}

namespace {

void FinishAction(ExternalAgentTaskRegistry::ActionCallback callback,
                  std::vector<actor::ActionResultWithLatencyInfo> results,
                  actor::TabObservationStrategy) {
  using Outcome = ExternalAgentTaskRegistry::ActionOutcome;
  Outcome outcome = results.empty() ? Outcome::kFailed : Outcome::kOk;
  for (const auto& result : results) {
    if (result.result && actor::IsOk(result.result->code)) {
      continue;
    }
    if (!result.result) {
      outcome = Outcome::kFailed;
      break;
    }
    // Chromium's site policy (scheme, risky or blocked sites, safe browsing,
    // enterprise policy, error pages) refused: not something to retry.
    using Code = actor::mojom::ActionResultCode;
    switch (result.result->code) {
      case Code::kUrlBlocked:
      case Code::kTriggeredNavigationBlocked:
      case Code::kExternalProtocolNavigationBlocked:
      case Code::kActionsBlockedForSiteRisk:
      case Code::kActionsBlockedSafeBrowsingDisabled:
      case Code::kActionsBlockedByEnterprisePolicy:
      case Code::kActionsBlockedForScheme:
      case Code::kActionsBlockedOnErrorPage:
        outcome = Outcome::kNotPermitted;
        break;
      default:
        outcome = Outcome::kFailed;
        break;
    }
    break;
  }
  std::move(callback).Run(outcome);
}

}  // namespace

void ExternalAgentTaskRegistry::PerformAction(
    actor::TaskId task_id,
    optimization_guide::proto::Actions actions,
    ActionCallback callback) {
  actions.set_task_id(task_id.value());
  actor::BuildToolRequestResult requests = actor::BuildToolRequest(actions);
  if (!requests.has_value()) {
    std::move(callback).Run(ActionOutcome::kFailed);
    return;
  }
  // The actor drops the reply if the task is stopped meanwhile; always answer.
  actor_service_->PerformActions(
      task_id, std::move(requests.value()), actor::ActorTaskMetadata(),
      base::BindOnce(&FinishAction,
                     mojo::WrapCallbackWithDefaultInvokeIfNotRun(
                         std::move(callback), ActionOutcome::kFailed)));
}

void ExternalAgentTaskRegistry::Navigate(const base::UnguessableToken& owner,
                                         actor::TaskId task_id,
                                         tabs::TabHandle tab,
                                         const GURL& url,
                                         ActionCallback callback) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  // No embedded credentials: they would be sent to the site on the user's
  // behalf, and a client has no business choosing them.
  if (!OwnsTab(owner, task_id, tab) || !url.is_valid() ||
      !url.SchemeIsHTTPOrHTTPS() || url.has_username() || url.has_password() ||
      !tasks_.at(task_id).granted_origin.IsSameOriginWith(url)) {
    std::move(callback).Run(ActionOutcome::kNotPermitted);
    return;
  }
  optimization_guide::proto::Actions actions;
  auto* navigate = actions.add_actions()->mutable_navigate();
  navigate->set_url(url.spec());
  navigate->set_tab_id(tab.raw_value());
  PerformAction(task_id, std::move(actions), std::move(callback));
}

void ExternalAgentTaskRegistry::MoveMouse(const base::UnguessableToken& owner,
                                          actor::TaskId task_id,
                                          tabs::TabHandle tab,
                                          int x,
                                          int y,
                                          ActionCallback callback) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  if (!OwnsTab(owner, task_id, tab) || !ShowsGrantedOrigin(task_id, tab)) {
    std::move(callback).Run(ActionOutcome::kNotPermitted);
    return;
  }
  optimization_guide::proto::Actions actions;
  auto* move = actions.add_actions()->mutable_move_mouse();
  move->set_tab_id(tab.raw_value());
  move->mutable_target()->mutable_coordinate()->set_x(x);
  move->mutable_target()->mutable_coordinate()->set_y(y);
  PerformAction(task_id, std::move(actions), std::move(callback));
}

void ExternalAgentTaskRegistry::Click(const base::UnguessableToken& owner,
                                      actor::TaskId task_id,
                                      tabs::TabHandle tab,
                                      int x,
                                      int y,
                                      ActionCallback callback) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  if (!OwnsTab(owner, task_id, tab) || !ShowsGrantedOrigin(task_id, tab)) {
    std::move(callback).Run(ActionOutcome::kNotPermitted);
    return;
  }
  optimization_guide::proto::Actions actions;
  auto* click = actions.add_actions()->mutable_click();
  click->set_tab_id(tab.raw_value());
  click->set_click_type(optimization_guide::proto::ClickAction::LEFT);
  click->set_click_count(optimization_guide::proto::ClickAction::SINGLE);
  click->mutable_target()->mutable_coordinate()->set_x(x);
  click->mutable_target()->mutable_coordinate()->set_y(y);
  PerformAction(task_id, std::move(actions), std::move(callback));
}

void ExternalAgentTaskRegistry::TypeText(const base::UnguessableToken& owner,
                                         actor::TaskId task_id,
                                         tabs::TabHandle tab,
                                         int x,
                                         int y,
                                         std::string text,
                                         bool press_enter,
                                         ActionCallback callback) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  if (!OwnsTab(owner, task_id, tab) || !ShowsGrantedOrigin(task_id, tab) ||
      text.size() > kMaxTypedTextLength || !base::IsStringUTF8(text)) {
    std::move(callback).Run(ActionOutcome::kNotPermitted);
    return;
  }
  optimization_guide::proto::Actions actions;
  auto* type = actions.add_actions()->mutable_type();
  type->set_tab_id(tab.raw_value());
  type->set_text(std::move(text));
  type->set_follow_by_enter(press_enter);
  type->set_mode(optimization_guide::proto::TypeAction::DELETE_EXISTING);
  type->mutable_target()->mutable_coordinate()->set_x(x);
  type->mutable_target()->mutable_coordinate()->set_y(y);
  PerformAction(task_id, std::move(actions), std::move(callback));
}

void ExternalAgentTaskRegistry::Scroll(const base::UnguessableToken& owner,
                                       actor::TaskId task_id,
                                       tabs::TabHandle tab,
                                       int x,
                                       int y,
                                       const std::string& direction,
                                       int distance,
                                       ActionCallback callback) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  using ScrollAction = optimization_guide::proto::ScrollAction;
  ScrollAction::ScrollDirection scroll_direction =
      ScrollAction::UNKNOWN_SCROLL_DIRECTION;
  if (direction == "up") {
    scroll_direction = ScrollAction::UP;
  } else if (direction == "down") {
    scroll_direction = ScrollAction::DOWN;
  } else if (direction == "left") {
    scroll_direction = ScrollAction::LEFT;
  } else if (direction == "right") {
    scroll_direction = ScrollAction::RIGHT;
  }
  if (!OwnsTab(owner, task_id, tab) || !ShowsGrantedOrigin(task_id, tab) ||
      scroll_direction == ScrollAction::UNKNOWN_SCROLL_DIRECTION ||
      distance < 1 || distance > kMaxScrollDistance) {
    std::move(callback).Run(ActionOutcome::kNotPermitted);
    return;
  }
  optimization_guide::proto::Actions actions;
  auto* scroll = actions.add_actions()->mutable_scroll();
  scroll->set_tab_id(tab.raw_value());
  scroll->set_direction(scroll_direction);
  scroll->set_distance(static_cast<float>(distance));
  scroll->mutable_target()->mutable_coordinate()->set_x(x);
  scroll->mutable_target()->mutable_coordinate()->set_y(y);
  PerformAction(task_id, std::move(actions), std::move(callback));
}

void ExternalAgentTaskRegistry::Screenshot(const base::UnguessableToken& owner,
                                           actor::TaskId task_id,
                                           tabs::TabHandle tab,
                                           int max_width,
                                           ScreenshotCallback callback) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  tabs::TabInterface* tab_interface = tab.Get();
  if (!OwnsTab(owner, task_id, tab) || !ShowsGrantedOrigin(task_id, tab) ||
      !tab_interface || max_width < 1 || max_width > kMaxScreenshotWidth) {
    std::move(callback).Run({});
    return;
  }
  content::WebContents* contents = tab_interface->GetContents();
  content::RenderWidgetHostView* view =
      contents->GetPrimaryMainFrame()->GetView();
  if (!view || !view->IsSurfaceAvailableForCopy()) {
    std::move(callback).Run({});
    return;
  }
  gfx::Size page_size = view->GetViewBounds().size();
  if (page_size.IsEmpty()) {
    page_size = gfx::Size(1280, 800);
  }
  const int width = std::min(max_width, page_size.width());
  const int height =
      std::max(1, static_cast<int>(static_cast<int64_t>(width) *
                                   page_size.height() / page_size.width()));
  // Keeps a hidden window painting until the copy is done.
  auto capturer = contents->IncrementCapturerCount(
      gfx::Size(), /*stay_hidden=*/true, /*stay_awake=*/false,
      /*is_activity=*/false);
  view->CopyFromSurface(
      gfx::Rect(), gfx::Size(width, height), base::Seconds(5),
      base::BindOnce(
          [](ScreenshotCallback callback, base::ScopedClosureRunner capturer,
             const content::CopyFromSurfaceResult& result) {
            std::vector<uint8_t> png;
            if (result.has_value() && !result->bitmap.drawsNothing()) {
              if (auto encoded = gfx::PNGCodec::EncodeBGRASkBitmap(
                      result->bitmap, /*discard_transparency=*/true)) {
                png = std::move(*encoded);
              }
            }
            std::move(callback).Run(std::move(png));
          },
          std::move(callback), std::move(capturer)));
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
    ++it;
  }
  // The windows stay up, now the user's: ReleaseToUser() may erase entries,
  // so it runs after the walk.
  for (actor::TaskId id : stopped_tasks) {
    ReleaseToUser(id, EndReason::kDisconnected);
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
  ReleaseToUser(task_id, EndReason::kFinished);
  actor_service_->StopTask(task_id,
                           actor::ActorTask::StoppedReason::kTaskComplete);
  spaces_changed_callbacks_.Notify();
  return true;
}

void ExternalAgentTaskRegistry::ReleaseToUser(actor::TaskId task_id,
                                              EndReason reason) {
  auto it = tasks_.find(task_id);
  if (it == tasks_.end()) {
    return;
  }
  BrowserWindowInterface* window = SpaceWindow(task_id);
  if (!window) {
    tasks_.erase(it);
    return;
  }
  Task& task = it->second;
  // The first reason stands: finishing stops the actor task, which reports
  // back here a second time.
  if (!task.owner.is_empty()) {
    task.end_reason = reason;
  }
  task.window = window->GetWeakPtr();
  task.owner = base::UnguessableToken();
  ++task.control_epoch;
  task.attention.clear();
  task.action_summary.clear();
}

bool ExternalAgentTaskRegistry::CloseSpace(actor::TaskId task_id) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  auto it = tasks_.find(task_id);
  if (it == tasks_.end()) {
    return false;
  }
  const bool agent_driven = !it->second.owner.is_empty();
  const bool was_pinned = it->second.pinned;
  base::WeakPtr<BrowserWindowInterface> window;
  if (BrowserWindowInterface* space_window = SpaceWindow(task_id)) {
    window = space_window->GetWeakPtr();
  }
  // The user's window first, so they are never left without one.
  RestoreUserWindow(task_id);
  tasks_.erase(task_id);
  if (agent_driven) {
    actor_service_->StopTask(task_id,
                             actor::ActorTask::StoppedReason::kTaskComplete);
  }
  if (window) {
    window->GetWindow()->Close();
  }
  if (was_pinned) {
    // Closing it on purpose unpins it.
    SavePinned();
  }
  spaces_changed_callbacks_.Notify();
  return true;
}

bool ExternalAgentTaskRegistry::RenameSpace(actor::TaskId task_id,
                                            std::u16string name) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  auto it = tasks_.find(task_id);
  const std::u16string_view trimmed =
      base::TrimWhitespace(name, base::TRIM_ALL);
  if (it == tasks_.end() || trimmed.empty() ||
      trimmed.size() > kMaxSpaceNameLength) {
    return false;
  }
  it->second.name = std::u16string(trimmed);
  spaces_changed_callbacks_.Notify();
  SavePinnedSoon();
  return true;
}

bool ExternalAgentTaskRegistry::SetPinned(actor::TaskId task_id, bool pinned) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  auto it = tasks_.find(task_id);
  if (it == tasks_.end()) {
    return false;
  }
  it->second.pinned = pinned;
  SavePinned();
  spaces_changed_callbacks_.Notify();
  return true;
}

void ExternalAgentTaskRegistry::SavePinnedSoon() {
  for (const auto& [id, task] : tasks_) {
    if (task.pinned) {
      SavePinned();
      return;
    }
  }
}

void ExternalAgentTaskRegistry::SavePinned() {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  constexpr size_t kMaxPinnedPages = 30;
  constexpr size_t kMaxPageLength = 2048;
  base::ListValue spaces;
  for (auto& [id, task] : tasks_) {
    if (!task.pinned) {
      continue;
    }
    // While the window is open its tabs are the truth; once it is closed the
    // last saved pages are kept, so the space still comes back.
    if (BrowserWindowInterface* window = SpaceWindow(id)) {
      std::vector<std::string> pages;
      TabStripModel* strip = window->GetTabStripModel();
      for (int i = 0; i < strip->count() && pages.size() < kMaxPinnedPages;
           ++i) {
        content::WebContents* contents = strip->GetWebContentsAt(i);
        const GURL& url = contents->GetLastCommittedURL();
        if (url.SchemeIsHTTPOrHTTPS() && url.spec().size() <= kMaxPageLength) {
          pages.push_back(url.spec());
        }
      }
      task.saved_pages = std::move(pages);
    }
    base::ListValue pages;
    for (const std::string& page : task.saved_pages) {
      pages.Append(page);
    }
    spaces.Append(base::DictValue()
                      .Set("name", base::UTF16ToUTF8(task.name))
                      .Set("pages", std::move(pages)));
  }
  const bool any = !spaces.empty();
  profile_->GetPrefs()->SetList(kPinnedSpacesPref, std::move(spaces));
  if (any && !pinned_save_timer_.IsRunning()) {
    pinned_save_timer_.Start(
        FROM_HERE, base::Seconds(15),
        base::BindRepeating(&ExternalAgentTaskRegistry::SavePinned,
                            base::Unretained(this)));
  } else if (!any) {
    pinned_save_timer_.Stop();
  }
}

void ExternalAgentTaskRegistry::RestorePinnedSpaces() {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  const base::ListValue saved =
      profile_->GetPrefs()->GetList(kPinnedSpacesPref).Clone();
  for (const base::Value& entry : saved) {
    const base::DictValue* dict = entry.GetIfDict();
    const std::string* name = dict ? dict->FindString("name") : nullptr;
    if (!name) {
      continue;
    }
    // Already up (restored before, or pinned in this run): not twice.
    const std::u16string name16 = base::UTF8ToUTF16(*name);
    if (std::ranges::any_of(tasks_, [&](const auto& item) {
          return item.second.pinned && item.second.name == name16;
        })) {
      continue;
    }
    std::vector<GURL> pages;
    if (const base::ListValue* list = dict->FindList("pages")) {
      for (const base::Value& page : *list) {
        const std::string* spec = page.GetIfString();
        GURL url = spec ? GURL(*spec) : GURL();
        if (url.is_valid() && url.SchemeIsHTTPOrHTTPS()) {
          pages.push_back(std::move(url));
        }
      }
    }
    const actor::TaskId id =
        CreateUserSpaceWithPages(name16, pages, /*show=*/false);
    if (!id.is_null()) {
      tasks_.at(id).pinned = true;
    }
  }
  SavePinned();
}

void ExternalAgentTaskRegistry::CloseUnpinned(bool only_stopped) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  std::vector<actor::TaskId> ids;
  for (const auto& [id, task] : tasks_) {
    if (task.pinned || (only_stopped && !task.owner.is_empty())) {
      continue;
    }
    ids.push_back(id);
  }
  for (actor::TaskId id : ids) {
    CloseSpace(id);
  }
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
  tasks_.at(task_id).attention.clear();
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
  // The user may be mid-way through something (a login that hops between
  // sites, say): handing the page back while a navigation is still waiting for
  // its response would stall it under the agent's navigation rules. Only that
  // counts: pages like ChatGPT never stop loading subresources, and must not
  // keep the user from handing the space back.
  for (const tabs::TabHandle& handle : tasks_.at(task_id).tabs) {
    tabs::TabInterface* tab = handle.Get();
    if (tab && tab->GetContents() &&
        tab->GetContents()->IsWaitingForResponse()) {
      return false;
    }
  }
  task->Resume();
  task = actor_service_->GetTask(task_id);
  if (!task || !task->IsUnderActorControl()) {
    return false;
  }
  // The agent carries on in the window the user is looking at: they stay
  // where they are and watch, and go back to their own window when they
  // choose ("Back to my window"), not when they hand the space back.
  tasks_.at(task_id).attention.clear();
  spaces_changed_callbacks_.Notify();
  return true;
}

bool ExternalAgentTaskRegistry::StopForUser(actor::TaskId task_id) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  auto it = tasks_.find(task_id);
  if (it == tasks_.end() || it->second.owner.is_empty() ||
      !actor_service_->GetTask(task_id)) {
    return false;
  }
  it->second.end_reason = EndReason::kStopped;
  if (BrowserWindowInterface* window = SpaceWindow(task_id)) {
    it->second.window = window->GetWeakPtr();
  }
  it->second.owner = base::UnguessableToken();
  ++it->second.control_epoch;
  // The space is the user's now and stays up; their own window comes back
  // beside it.
  RestoreUserWindow(task_id);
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
      if (!it->second.owner.is_empty()) {
        it->second.end_reason = EndReason::kStopped;
      }
      it->second.owner = base::UnguessableToken();
      ++it->second.control_epoch;
    } else {
      ReleaseToUser(task.id(), EndReason::kFinished);
    }
  } else if (task.IsUnderUserControl()) {
    ++it->second.control_epoch;
  }
}

}  // namespace ai_chat
