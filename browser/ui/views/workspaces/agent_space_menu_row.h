/* Copyright (c) 2026 The Brave Authors. All rights reserved.
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this file,
 * You can obtain one at https://mozilla.org/MPL/2.0/. */

#ifndef BRAVE_BROWSER_UI_VIEWS_WORKSPACES_AGENT_SPACE_MENU_ROW_H_
#define BRAVE_BROWSER_UI_VIEWS_WORKSPACES_AGENT_SPACE_MENU_ROW_H_

#include "brave/components/ai_chat/core/common/buildflags/buildflags.h"

#if BUILDFLAG(ENABLE_BRAVE_AI_CHAT_AGENT_PROFILE)
#include <memory>
#include <string>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/timer/timer.h"
#include "brave/browser/ui/views/workspaces/agent_space_context_menu.h"
#include "brave/browser/ui/views/workspaces/agent_spaces_model.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/mojom/menu_source_type.mojom-forward.h"
#include "ui/views/context_menu_controller.h"
#include "ui/views/view.h"

class BrowserWindowInterface;

namespace views {
class Label;
}

namespace workspaces {

// One agent space in the toolbar menu: status dot, name, who controls it and
// what it is doing, with Take over / Return and Stop underneath. Clicking the
// row opens the space.
class AgentSpaceMenuRow : public views::View,
                          public views::ContextMenuController {
  METADATA_HEADER(AgentSpaceMenuRow, views::View)

 public:
  using Entry = AgentSpacesModel::Entry;

  // `from` is the window the menu belongs to: opening the space puts it in
  // that window's place. `on_opened` runs once the space has been opened.
  AgentSpaceMenuRow(Entry entry,
                    BrowserWindowInterface* from,
                    base::RepeatingClosure on_opened);
  AgentSpaceMenuRow(const AgentSpaceMenuRow&) = delete;
  AgentSpaceMenuRow& operator=(const AgentSpaceMenuRow&) = delete;
  ~AgentSpaceMenuRow() override;

  std::u16string GetSubtitleForTesting() const;
  views::View* GetActionsForTesting() const { return actions_; }

  // views::View:
  bool OnMousePressed(const ui::MouseEvent& event) override;
  void OnMouseEntered(const ui::MouseEvent& event) override;
  void OnMouseExited(const ui::MouseEvent& event) override;
  ui::Cursor GetCursor(const ui::MouseEvent& event) override;

  // views::ContextMenuController:
  void ShowContextMenuForViewImpl(
      views::View* source,
      const gfx::Point& point,
      ui::mojom::MenuSourceType source_type) override;

 private:
  void OnControl();
  void OnStop();
  void ClearRefusal();
  void RefreshSubtitle();

  Entry entry_;
  raw_ptr<BrowserWindowInterface> from_;
  base::RepeatingClosure on_opened_;
  std::unique_ptr<AgentSpaceContextMenu> context_menu_;
  bool refused_ = false;
  raw_ptr<views::Label> subtitle_ = nullptr;
  raw_ptr<views::View> actions_ = nullptr;
  base::OneShotTimer refusal_timer_;
  base::WeakPtrFactory<AgentSpaceMenuRow> weak_factory_{this};
};

}  // namespace workspaces
#endif  // BUILDFLAG(ENABLE_BRAVE_AI_CHAT_AGENT_PROFILE)

#endif  // BRAVE_BROWSER_UI_VIEWS_WORKSPACES_AGENT_SPACE_MENU_ROW_H_
