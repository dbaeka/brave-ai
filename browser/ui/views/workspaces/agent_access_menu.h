// Copyright (c) 2026 The Brave Authors. All rights reserved.
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this file,
// You can obtain one at https://mozilla.org/MPL/2.0/.

#ifndef BRAVE_BROWSER_UI_VIEWS_WORKSPACES_AGENT_ACCESS_MENU_H_
#define BRAVE_BROWSER_UI_VIEWS_WORKSPACES_AGENT_ACCESS_MENU_H_

#include "brave/components/ai_chat/core/common/buildflags/buildflags.h"

#if BUILDFLAG(ENABLE_BRAVE_AI_CHAT_AGENT_PROFILE)
#include <memory>
#include <string>
#include <vector>

#include "ui/menus/simple_menu_model.h"

namespace views {
class MenuRunner;
class View;
}  // namespace views

namespace workspaces {

// Which external programs may use AI browsing, and which sites the user wants
// to be asked about every time. Each entry is an action that takes it away.
class AgentAccessMenu : public ui::SimpleMenuModel::Delegate {
 public:
  static constexpr int kRevokeBase = 100;
  static constexpr int kStopAskingBase = 200;

  AgentAccessMenu();
  AgentAccessMenu(const AgentAccessMenu&) = delete;
  AgentAccessMenu& operator=(const AgentAccessMenu&) = delete;
  ~AgentAccessMenu() override;

  // Shows the menu under `anchor`.
  void Run(views::View* anchor);

  ui::SimpleMenuModel* model() { return &model_; }

  // ui::SimpleMenuModel::Delegate:
  void ExecuteCommand(int command_id, int event_flags) override;

 private:
  std::vector<std::string> clients_;
  std::vector<std::string> origins_;
  ui::SimpleMenuModel model_{this};
  std::unique_ptr<views::MenuRunner> runner_;
};

}  // namespace workspaces
#endif  // BUILDFLAG(ENABLE_BRAVE_AI_CHAT_AGENT_PROFILE)

#endif  // BRAVE_BROWSER_UI_VIEWS_WORKSPACES_AGENT_ACCESS_MENU_H_
