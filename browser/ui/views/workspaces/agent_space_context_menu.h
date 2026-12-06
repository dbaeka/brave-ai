/* Copyright (c) 2026 The Brave Authors. All rights reserved.
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this file,
 * You can obtain one at https://mozilla.org/MPL/2.0/. */

#ifndef BRAVE_BROWSER_UI_VIEWS_WORKSPACES_AGENT_SPACE_CONTEXT_MENU_H_
#define BRAVE_BROWSER_UI_VIEWS_WORKSPACES_AGENT_SPACE_CONTEXT_MENU_H_

#include "brave/components/ai_chat/core/common/buildflags/buildflags.h"

#if BUILDFLAG(ENABLE_BRAVE_AI_CHAT_AGENT_PROFILE)
#include <memory>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "brave/browser/ui/views/workspaces/agent_spaces_model.h"
#include "ui/base/mojom/menu_source_type.mojom-forward.h"
#include "ui/menus/simple_menu_model.h"

class BrowserWindowInterface;

namespace gfx {
class Point;
}

namespace views {
class MenuRunner;
class View;
}  // namespace views

namespace workspaces {

// The right-click menu of an agent space. A space opens in the window its
// profile already has; "Open in new window" is the explicit way to give it a
// window of its own.
class AgentSpaceContextMenu : public ui::SimpleMenuModel::Delegate {
 public:
  enum Command {
    kOpen = 1,
    kOpenInNewWindow,
    kRename,
    kClose,
    kAlwaysAsk,
    kPin
  };

  // `from` is the window the user is in: "Open" puts the space in its place,
  // "Open in new window" next to it. `on_opened` runs after the space opened.
  AgentSpaceContextMenu(AgentSpacesModel::Entry entry,
                        BrowserWindowInterface* from,
                        base::RepeatingClosure on_opened);
  AgentSpaceContextMenu(const AgentSpaceContextMenu&) = delete;
  AgentSpaceContextMenu& operator=(const AgentSpaceContextMenu&) = delete;
  ~AgentSpaceContextMenu() override;

  // Shows the menu at `point` (screen coordinates), owned by `source`'s widget.
  void Run(views::View* source,
           const gfx::Point& point,
           ui::mojom::MenuSourceType source_type);

  ui::SimpleMenuModel* model() { return &model_; }

  // ui::SimpleMenuModel::Delegate:
  void ExecuteCommand(int command_id, int event_flags) override;
  bool IsCommandIdChecked(int command_id) const override;

 private:
  AgentSpacesModel::Entry entry_;
  raw_ptr<BrowserWindowInterface> from_;
  base::RepeatingClosure on_opened_;
  ui::SimpleMenuModel model_{this};
  std::unique_ptr<views::MenuRunner> runner_;
};

}  // namespace workspaces
#endif  // BUILDFLAG(ENABLE_BRAVE_AI_CHAT_AGENT_PROFILE)

#endif  // BRAVE_BROWSER_UI_VIEWS_WORKSPACES_AGENT_SPACE_CONTEXT_MENU_H_
