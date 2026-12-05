/* Copyright (c) 2026 The Brave Authors. All rights reserved.
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this file,
 * You can obtain one at https://mozilla.org/MPL/2.0/. */

#ifndef BRAVE_BROWSER_UI_VIEWS_WORKSPACES_AGENT_SPACES_OVERVIEW_DIALOG_H_
#define BRAVE_BROWSER_UI_VIEWS_WORKSPACES_AGENT_SPACES_OVERVIEW_DIALOG_H_

#include "brave/components/ai_chat/core/common/buildflags/buildflags.h"

#if BUILDFLAG(ENABLE_BRAVE_AI_CHAT_AGENT_PROFILE)
#include "base/callback_list.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "ui/gfx/native_ui_types.h"
#include "ui/views/window/dialog_delegate.h"

class Profile;

namespace views {
class Label;
class View;
}  // namespace views

namespace workspaces {

// Window listing every agent space as a grid of live cards: 3 columns when the
// window is wide enough (about 900 dip), 2 otherwise.
class AgentSpacesOverviewDialog : public views::DialogDelegate {
 public:
  explicit AgentSpacesOverviewDialog(Profile* profile);
  AgentSpacesOverviewDialog(const AgentSpacesOverviewDialog&) = delete;
  AgentSpacesOverviewDialog& operator=(const AgentSpacesOverviewDialog&) =
      delete;
  ~AgentSpacesOverviewDialog() override;

  // Opens the overview, or raises it if it is already open. The window owns
  // itself and goes away when closed; the returned widget is valid until
  // then.
  static views::Widget* Show(Profile* profile, gfx::NativeWindow parent);
  // The open overview window, or null.
  static views::Widget* GetOpenWidgetForTesting();

 private:
  void RebuildSpaces();
  void ScheduleRefresh();

  raw_ptr<Profile> profile_;
  raw_ptr<views::View> grid_ = nullptr;
  raw_ptr<views::Label> count_label_ = nullptr;
  raw_ptr<views::Label> empty_label_ = nullptr;
  base::CallbackListSubscription spaces_changed_subscription_;
  base::WeakPtrFactory<AgentSpacesOverviewDialog> weak_factory_{this};
};

}  // namespace workspaces
#endif

#endif  // BRAVE_BROWSER_UI_VIEWS_WORKSPACES_AGENT_SPACES_OVERVIEW_DIALOG_H_
