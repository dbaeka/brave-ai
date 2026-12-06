/* Copyright (c) 2026 The Brave Authors. All rights reserved.
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this file,
 * You can obtain one at https://mozilla.org/MPL/2.0/. */

#include "brave/browser/ui/views/agent_overlay/agent_overlay_controller.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <utility>

#include "base/functional/bind.h"
#include "base/location.h"
#include "base/task/single_thread_task_runner.h"
#include "base/timer/timer.h"
#include "brave/browser/ai_chat/external_agent_task_registry.h"
#include "brave/browser/ai_chat/external_agent_task_registry_factory.h"
#include "brave/browser/ui/views/agent_overlay/agent_overlay_prefs.h"
#include "brave/browser/ui/views/agent_overlay/agent_overlay_view.h"
#include "brave/components/ai_chat/core/common/features.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "components/grit/brave_components_strings.h"
#include "components/prefs/pref_service.h"
#include "components/tabs/public/tab_interface.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/views/view.h"
#include "ui/views/widget/widget.h"

AgentOverlayController::AgentOverlayController(BrowserWindowInterface* browser,
                                               Profile* profile)
    : browser_(browser), profile_(profile) {
  browser_->GetTabStripModel()->AddObserver(this);
  registry_ = ai_chat::ExternalAgentTaskRegistryFactory::GetForProfile(profile);
  pref_change_registrar_.Init(profile->GetPrefs());
  for (const char* pref : {ai_chat::agent_overlay_prefs::kEnabled,
                           ai_chat::agent_overlay_prefs::kGlowEnabled,
                           ai_chat::agent_overlay_prefs::kDotsEnabled,
                           ai_chat::agent_overlay_prefs::kAgentColors,
                           ai_chat::agent_overlay_prefs::kUserActionColors}) {
    pref_change_registrar_.Add(
        pref, base::BindRepeating(&AgentOverlayController::ScheduleRefresh,
                                  weak_factory_.GetWeakPtr()));
  }
  if (registry_) {
    spaces_subscription_ = registry_->AddSpacesChangedCallback(
        base::BindRepeating(&AgentOverlayController::ScheduleRefresh,
                            weak_factory_.GetWeakPtr()));
  }
  Refresh();
}

AgentOverlayController::~AgentOverlayController() {
  browser_->GetTabStripModel()->RemoveObserver(this);
  if (view_ && view_->parent()) {
    // Removing the child deletes it.
    view_->parent()->RemoveChildViewT(view_.get());
  }
}

void AgentOverlayController::OnTabStripModelChanged(
    TabStripModel*,
    const TabStripModelChange&,
    const TabStripSelectionChange&) {
  ScheduleRefresh();
}

void AgentOverlayController::OnViewBoundsChanged(views::View* observed_view) {
  if (view_) {
    view_->SetBoundsRect(observed_view->GetLocalBounds());
  }
}

void AgentOverlayController::OnViewIsDeleting(views::View*) {
  browser_view_observation_.Reset();
  view_ = nullptr;
}

void AgentOverlayController::ScheduleRefresh() {
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&AgentOverlayController::Refresh,
                                weak_factory_.GetWeakPtr()));
}

void AgentOverlayController::Refresh() {
  if (!registry_ || !profile_->GetPrefs()->GetBoolean(
                        ai_chat::agent_overlay_prefs::kEnabled)) {
    if (view_) {
      view_->SetAnimating(false);
      view_->SetVisible(false);
      view_->ResetPosition();
    }
    return;
  }
  tabs::TabInterface* active = browser_->GetActiveTabInterface();
  if (!active) {
    if (view_) {
      view_->SetAnimating(false);
      view_->SetVisible(false);
      view_->ResetPosition();
    }
    return;
  }
  std::optional<ai_chat::ExternalAgentTaskRegistry::Space> selected;
  for (auto& space : registry_->GetSpaces()) {
    if (std::find(space.tabs.begin(), space.tabs.end(), active->GetHandle()) !=
        space.tabs.end()) {
      selected = std::move(space);
      break;
    }
  }
  if (!selected ||
      selected->state ==
          ai_chat::ExternalAgentTaskRegistry::SpaceState::kUserOwned) {
    if (view_) {
      view_->SetAnimating(false);
      view_->SetVisible(false);
      view_->ResetPosition();
    }
    return;
  }

  auto* browser_view = BrowserView::GetBrowserViewForBrowser(browser_);
  if (!browser_view) {
    return;
  }
  if (!browser_view_observation_.IsObserving()) {
    browser_view_observation_.Observe(browser_view);
  }
  current_task_id_ = selected->id.value();
  if (!view_) {
    view_ = browser_view->AddChildView(std::make_unique<AgentOverlayView>(
        ai_chat::agent_overlay_prefs::GetColors(
            profile_->GetPrefs(),
            selected->state ==
                ai_chat::ExternalAgentTaskRegistry::SpaceState::kUserControl),
        profile_->GetPrefs()->GetBoolean(
            ai_chat::agent_overlay_prefs::kGlowEnabled),
        profile_->GetPrefs()->GetBoolean(
            ai_chat::agent_overlay_prefs::kDotsEnabled),
        base::BindRepeating(&AgentOverlayController::OnControl,
                            weak_factory_.GetWeakPtr(), false),
        base::BindRepeating(&AgentOverlayController::OnControl,
                            weak_factory_.GetWeakPtr(), true),
        base::BindRepeating(&AgentOverlayController::OnStop,
                            weak_factory_.GetWeakPtr())));
    view_->SetBoundsRect(browser_view->GetLocalBounds());
  }
  const bool user_action =
      selected->state ==
      ai_chat::ExternalAgentTaskRegistry::SpaceState::kUserControl;
  view_->SetColors(ai_chat::agent_overlay_prefs::GetColors(profile_->GetPrefs(),
                                                           user_action));
  view_->SetEffects(profile_->GetPrefs()->GetBoolean(
                        ai_chat::agent_overlay_prefs::kGlowEnabled),
                    profile_->GetPrefs()->GetBoolean(
                        ai_chat::agent_overlay_prefs::kDotsEnabled));
  if (!resume_refused_timer_.IsRunning()) {
    const bool needs_user = user_action && !selected->attention.empty();
    view_->SetSpace(selected->name,
                    l10n_util::GetStringUTF16(
                        needs_user    ? IDS_AGENT_SPACE_NEEDS_YOU
                        : user_action ? IDS_AGENT_SPACE_TAKEOVER
                                      : IDS_AGENT_OVERLAY_AGENT_CONTROL),
                    needs_user ? selected->attention : selected->action_summary,
                    user_action);
  }
  view_->SetVisible(true);
  view_->SetBoundsRect(browser_view->GetLocalBounds());
  view_->SetAnimating(!user_action);
}

void AgentOverlayController::OnControl(bool resume) {
  if (registry_) {
    const actor::TaskId task_id(current_task_id_);
    if (resume) {
      if (!registry_->ResumeFromUser(task_id)) {
        OnResumeRefused();
      }
    } else {
      registry_->PauseForUser(task_id);
    }
  }
  ScheduleRefresh();
}

void AgentOverlayController::OnStop() {
  if (registry_) {
    registry_->StopForUser(actor::TaskId(current_task_id_));
  }
  ScheduleRefresh();
}

void AgentOverlayController::OnResumeRefused() {
  if (view_) {
    view_->SetStatus(l10n_util::GetStringUTF16(IDS_AGENT_SPACE_RESUME_REFUSED));
    resume_refused_timer_.Start(
        FROM_HERE, base::Seconds(4),
        base::BindOnce(&AgentOverlayController::ScheduleRefresh,
                       weak_factory_.GetWeakPtr()));
  }
}
