/* Copyright (c) 2026 The Brave Authors. All rights reserved.
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this file,
 * You can obtain one at https://mozilla.org/MPL/2.0/. */

#ifndef BRAVE_BROWSER_UI_VIEWS_WORKSPACES_WORKSPACES_BUBBLE_VIEW_H_
#define BRAVE_BROWSER_UI_VIEWS_WORKSPACES_WORKSPACES_BUBBLE_VIEW_H_

#include <map>
#include <string>

#include "base/callback_list.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "brave/components/ai_chat/core/common/buildflags/buildflags.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/view.h"

class Profile;

// Bubble that lists the saved workspaces ("spaces") for the active profile and
// exposes actions to restore, delete, or save a new one. The bubble is the
// primary entry point for the workspaces UI and is anchored to the workspaces
// button in the tab strip.
//
// Rather than inherit from the deprecated views::BubbleDialogDelegateView
// (a combined delegate and View), this inherits from
// views::BubbleDialogDelegate and installs a separate contents view via
// SetContentsView(). Its widget uses the CLIENT_OWNS_WIDGET model and is owned
// by WorkspacesBubbleController.
class WorkspacesBubbleView : public views::BubbleDialogDelegate {
 public:
  // Internal name set on the bubble's widget; lets tests identify it.
  static constexpr char kWidgetName[] = "WorkspacesBubbleView";

  // |profile| supplies the workspace service used for lookups and must outlive
  // this bubble. |on_save_workspace| is run when the user activates the Save
  // action.
  WorkspacesBubbleView(views::View* anchor_view,
                       Profile* profile,
                       base::RepeatingClosure on_save_workspace);
  ~WorkspacesBubbleView() override;

 private:
  void OnSaveClicked();
  void OnWorkspaceSelected(const std::string& name);
  void OnDeleteClicked(const std::string& name);
#if BUILDFLAG(ENABLE_BRAVE_AI_CHAT_AGENT_PROFILE)
  void RebuildAgentSpaces();
  void ScheduleAgentSpacesRefresh();
  void OnAgentSpaceSelected(int task_id);
  void OnAgentSpaceControl(int task_id, bool resume);
  void OnAgentSpaceStop(int task_id);
  void OnAgentOverview();
  void ClearResumeRefused(int task_id);
#endif

  const raw_ptr<Profile> profile_;
  base::RepeatingClosure on_save_workspace_;
#if BUILDFLAG(ENABLE_BRAVE_AI_CHAT_AGENT_PROFILE)
  // Owned by the contents view tree; holds the rows rebuilt on each change.
  raw_ptr<views::View> agent_container_ = nullptr;
  base::CallbackListSubscription spaces_changed_subscription_;
  std::map<int, base::TimeTicks> resume_refused_until_;
#endif
  base::WeakPtrFactory<WorkspacesBubbleView> weak_factory_{this};
};

#endif  // BRAVE_BROWSER_UI_VIEWS_WORKSPACES_WORKSPACES_BUBBLE_VIEW_H_
