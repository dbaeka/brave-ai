/* Copyright (c) 2026 The Brave Authors. All rights reserved.
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this file,
 * You can obtain one at https://mozilla.org/MPL/2.0/. */

#ifndef BRAVE_BROWSER_UI_VIEWS_WORKSPACES_AGENT_NEW_SPACE_MENU_H_
#define BRAVE_BROWSER_UI_VIEWS_WORKSPACES_AGENT_NEW_SPACE_MENU_H_

#include "brave/components/ai_chat/core/common/buildflags/buildflags.h"

#if BUILDFLAG(ENABLE_BRAVE_AI_CHAT_AGENT_PROFILE)
#include <memory>
#include <string>
#include <vector>

#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "ui/menus/simple_menu_model.h"

class BrowserWindowInterface;

namespace views {
class MenuRunner;
class View;
}  // namespace views

namespace workspaces {

// Which AI browsing profile a new space of the user's own goes in, when there
// is more than one: one item per profile.
class AgentNewSpaceMenu : public ui::SimpleMenuModel::Delegate {
 public:
  static constexpr int kProfileBase = 1;

  // `from` is the window the user is in; `done` runs as for
  // AgentSpacesModel::CreateUserSpace().
  AgentNewSpaceMenu(BrowserWindowInterface* from,
                    base::RepeatingCallback<void(bool)> done);
  AgentNewSpaceMenu(const AgentNewSpaceMenu&) = delete;
  AgentNewSpaceMenu& operator=(const AgentNewSpaceMenu&) = delete;
  ~AgentNewSpaceMenu() override;

  // Shows the menu under `anchor`.
  void Run(views::View* anchor);

  ui::SimpleMenuModel* model() { return &model_; }

  // ui::SimpleMenuModel::Delegate:
  void ExecuteCommand(int command_id, int event_flags) override;

 private:
  base::WeakPtr<BrowserWindowInterface> from_;
  base::RepeatingCallback<void(bool)> done_;
  std::vector<std::string> slugs_;
  ui::SimpleMenuModel model_{this};
  std::unique_ptr<views::MenuRunner> runner_;
};

}  // namespace workspaces
#endif  // BUILDFLAG(ENABLE_BRAVE_AI_CHAT_AGENT_PROFILE)

#endif  // BRAVE_BROWSER_UI_VIEWS_WORKSPACES_AGENT_NEW_SPACE_MENU_H_
