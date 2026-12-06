/* Copyright (c) 2026 The Brave Authors. All rights reserved.
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this file,
 * You can obtain one at https://mozilla.org/MPL/2.0/. */

#include "brave/browser/ui/views/workspaces/agent_space_context_menu.h"

#if BUILDFLAG(ENABLE_BRAVE_AI_CHAT_AGENT_PROFILE)
#include <utility>

#include "base/strings/utf_string_conversions.h"
#include "brave/browser/ui/views/workspaces/agent_space_dialogs.h"
#include "components/grit/brave_components_strings.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/ui_base_types.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/controls/menu/menu_runner.h"
#include "ui/views/view.h"
#include "ui/views/widget/widget.h"

namespace workspaces {

AgentSpaceContextMenu::AgentSpaceContextMenu(AgentSpacesModel::Entry entry,
                                             BrowserWindowInterface* from,
                                             base::RepeatingClosure on_opened)
    : entry_(std::move(entry)), from_(from), on_opened_(std::move(on_opened)) {
  const bool has_tab = !entry_.space.tabs.empty();
  model_.AddItem(kOpen, l10n_util::GetStringUTF16(IDS_AGENT_SPACE_MENU_OPEN));
  model_.AddItem(kOpenInNewWindow, l10n_util::GetStringUTF16(
                                       IDS_AGENT_SPACE_MENU_OPEN_NEW_WINDOW));
  // A space without a tab has nothing to open.
  model_.SetEnabledAt(*model_.GetIndexOfCommandId(kOpen), has_tab);
  model_.SetEnabledAt(*model_.GetIndexOfCommandId(kOpenInNewWindow), has_tab);
  model_.AddSeparator(ui::NORMAL_SEPARATOR);
  model_.AddCheckItem(kPin,
                      l10n_util::GetStringUTF16(IDS_AGENT_SPACE_MENU_PIN));
  model_.AddItem(kRename,
                 l10n_util::GetStringUTF16(IDS_AGENT_SPACE_MENU_RENAME));
  model_.AddItem(kClose, l10n_util::GetStringUTF16(IDS_AGENT_SPACE_MENU_CLOSE));
  model_.SetEnabledAt(*model_.GetIndexOfCommandId(kRename), from_ != nullptr);
  // Access is granted to a program, not a site; this marks a site the user
  // wants to be asked about each time anyway. A space the user made has no
  // site.
  if (!entry_.space.origin.opaque()) {
    model_.AddSeparator(ui::NORMAL_SEPARATOR);
    model_.AddCheckItem(
        kAlwaysAsk, l10n_util::GetStringFUTF16(
                        IDS_AGENT_SPACE_MENU_ALWAYS_ASK,
                        base::UTF8ToUTF16(entry_.space.origin.Serialize())));
  }
}

bool AgentSpaceContextMenu::IsCommandIdChecked(int command_id) const {
  if (command_id == kPin) {
    return entry_.space.pinned;
  }
  return command_id == kAlwaysAsk && AgentSpacesModel::IsAlwaysAsk(entry_);
}

AgentSpaceContextMenu::~AgentSpaceContextMenu() = default;

void AgentSpaceContextMenu::Run(views::View* source,
                                const gfx::Point& point,
                                ui::mojom::MenuSourceType source_type) {
  runner_ = std::make_unique<views::MenuRunner>(
      &model_,
      views::MenuRunner::HAS_MNEMONICS | views::MenuRunner::CONTEXT_MENU);
  runner_->RunMenuAt(source->GetWidget(), /*button_controller=*/nullptr,
                     gfx::Rect(point, gfx::Size()),
                     views::MenuAnchorPosition::kTopLeft, source_type);
}

void AgentSpaceContextMenu::ExecuteCommand(int command_id, int event_flags) {
  if (command_id == kAlwaysAsk) {
    AgentSpacesModel::SetAlwaysAsk(entry_,
                                   !AgentSpacesModel::IsAlwaysAsk(entry_));
    return;
  }
  if (command_id == kPin) {
    AgentSpacesModel::SetPinned(entry_, !entry_.space.pinned);
    return;
  }
  if (command_id == kClose) {
    CloseAgentSpaceAskingFirst(entry_, from_);
    return;
  }
  if (command_id == kRename) {
    ShowAgentSpaceRenameDialog(entry_, from_);
    return;
  }
  const bool opened = command_id == kOpenInNewWindow
                          ? AgentSpacesModel::OpenInNewWindow(entry_, from_)
                          : AgentSpacesModel::Activate(entry_, from_);
  if (opened && on_opened_) {
    on_opened_.Run();
  }
}

}  // namespace workspaces
#endif  // BUILDFLAG(ENABLE_BRAVE_AI_CHAT_AGENT_PROFILE)
