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

#include "base/memory/weak_ptr.h"
#include "ui/menus/simple_menu_model.h"

class BrowserWindowInterface;

namespace views {
class MenuRunner;
class View;
}  // namespace views

namespace workspaces {

// Which external programs may use AI browsing, and which sites the user wants
// to be asked about every time (each entry is an action that takes it away),
// then the settings of AI browsing and the actions that close spaces in bulk.
class AgentAccessMenu : public ui::SimpleMenuModel::Delegate {
 public:
  static constexpr int kAllowPrograms = 10;
  static constexpr int kGlow = 11;
  static constexpr int kDots = 12;
  static constexpr int kColour = 13;
  static constexpr int kCloseStopped = 14;
  static constexpr int kCloseAll = 15;
  static constexpr int kColourBase = 20;
  static constexpr int kRevokeBase = 100;
  static constexpr int kStopAskingBase = 200;

  // `from` is the window the user is in, which a confirmation is shown in.
  explicit AgentAccessMenu(BrowserWindowInterface* from = nullptr);
  AgentAccessMenu(const AgentAccessMenu&) = delete;
  AgentAccessMenu& operator=(const AgentAccessMenu&) = delete;
  ~AgentAccessMenu() override;

  // Shows the menu under `anchor`.
  void Run(views::View* anchor);

  ui::SimpleMenuModel* model() { return &model_; }

  // ui::SimpleMenuModel::Delegate:
  bool IsCommandIdChecked(int command_id) const override;
  void ExecuteCommand(int command_id, int event_flags) override;

 private:
  base::WeakPtr<BrowserWindowInterface> from_;
  std::vector<std::string> clients_;
  std::vector<std::string> origins_;
  // Declared before the model that points at it.
  ui::SimpleMenuModel colour_menu_{this};
  ui::SimpleMenuModel model_{this};
  std::unique_ptr<views::MenuRunner> runner_;
};

}  // namespace workspaces
#endif  // BUILDFLAG(ENABLE_BRAVE_AI_CHAT_AGENT_PROFILE)

#endif  // BRAVE_BROWSER_UI_VIEWS_WORKSPACES_AGENT_ACCESS_MENU_H_
