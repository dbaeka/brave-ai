/* Copyright (c) 2026 The Brave Authors. All rights reserved.
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this file,
 * You can obtain one at https://mozilla.org/MPL/2.0/. */

#ifndef BRAVE_BROWSER_UI_VIEWS_AGENT_OVERLAY_AGENT_OVERLAY_CONTROLLER_H_
#define BRAVE_BROWSER_UI_VIEWS_AGENT_OVERLAY_AGENT_OVERLAY_CONTROLLER_H_

#include <memory>
#include <optional>

#include "base/callback_list.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/timer/timer.h"
#include "chrome/browser/ui/tabs/tab_strip_model_observer.h"
#include "components/prefs/pref_change_registrar.h"
#include "ui/views/view_observer.h"

class BrowserWindowInterface;
class Profile;
class AgentOverlayView;

namespace ai_chat {
class ExternalAgentTaskRegistry;
}  // namespace ai_chat

class AgentOverlayController : public TabStripModelObserver,
                               public views::ViewObserver {
 public:
  AgentOverlayController(BrowserWindowInterface* browser, Profile* profile);
  ~AgentOverlayController() override;
  AgentOverlayController(const AgentOverlayController&) = delete;
  AgentOverlayController& operator=(const AgentOverlayController&) = delete;

 private:
  void Refresh();
  void ScheduleRefresh();
  void OnControl(bool resume);
  void OnStop();
  void OnResumeRefused();
  void OnTabStripModelChanged(
      TabStripModel* tab_strip_model,
      const TabStripModelChange& change,
      const TabStripSelectionChange& selection) override;
  void OnViewBoundsChanged(views::View* observed_view) override;
  void OnViewIsDeleting(views::View* observed_view) override;

  raw_ptr<BrowserWindowInterface> browser_;
  raw_ptr<Profile> profile_;
  raw_ptr<ai_chat::ExternalAgentTaskRegistry> registry_ = nullptr;
  raw_ptr<AgentOverlayView> view_ = nullptr;
  int current_task_id_ = 0;
  base::CallbackListSubscription spaces_subscription_;
  PrefChangeRegistrar pref_change_registrar_;
  base::ScopedObservation<views::View, views::ViewObserver>
      browser_view_observation_{this};
  base::OneShotTimer resume_refused_timer_;
  base::WeakPtrFactory<AgentOverlayController> weak_factory_{this};
};

#endif  // BRAVE_BROWSER_UI_VIEWS_AGENT_OVERLAY_AGENT_OVERLAY_CONTROLLER_H_
