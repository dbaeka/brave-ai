// Copyright (c) 2026 The Brave Authors. All rights reserved.
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this file,
// You can obtain one at https://mozilla.org/MPL/2.0/.

#include "brave/browser/ui/views/workspaces/agent_access_menu.h"

#if BUILDFLAG(ENABLE_BRAVE_AI_CHAT_AGENT_PROFILE)

#include "base/strings/utf_string_conversions.h"
#include "brave/browser/ui/views/workspaces/agent_space_dialogs.h"
#include "brave/browser/ui/views/workspaces/agent_spaces_model.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "components/grit/brave_components_strings.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/mojom/menu_source_type.mojom.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/controls/menu/menu_runner.h"
#include "ui/views/view.h"
#include "ui/views/widget/widget.h"

namespace workspaces {

AgentAccessMenu::AgentAccessMenu(BrowserWindowInterface* from)
    : from_(from ? from->GetWeakPtr() : nullptr),
      clients_(AgentSpacesModel::AllowedClients()),
      origins_(AgentSpacesModel::AlwaysAskOrigins()) {
  for (size_t i = 0; i < clients_.size(); ++i) {
    model_.AddItem(kRevokeBase + static_cast<int>(i),
                   l10n_util::GetStringFUTF16(IDS_AGENT_ACCESS_REVOKE,
                                              base::UTF8ToUTF16(clients_[i])));
  }
  if (!clients_.empty() && !origins_.empty()) {
    model_.AddSeparator(ui::NORMAL_SEPARATOR);
  }
  for (size_t i = 0; i < origins_.size(); ++i) {
    model_.AddItem(kStopAskingBase + static_cast<int>(i),
                   l10n_util::GetStringFUTF16(IDS_AGENT_ACCESS_STOP_ASKING,
                                              base::UTF8ToUTF16(origins_[i])));
  }
  if (clients_.empty() && origins_.empty()) {
    const int kNone = kRevokeBase - 1;
    model_.AddItem(kNone, l10n_util::GetStringUTF16(IDS_AGENT_ACCESS_NONE));
    model_.SetEnabledAt(0, false);
  }

  model_.AddSeparator(ui::NORMAL_SEPARATOR);
  model_.AddCheckItem(kAllowPrograms, l10n_util::GetStringUTF16(
                                          IDS_AGENT_ACCESS_ALLOW_PROGRAMS));
  model_.AddCheckItem(kGlow, l10n_util::GetStringUTF16(IDS_AGENT_ACCESS_GLOW));
  model_.AddCheckItem(kDots, l10n_util::GetStringUTF16(IDS_AGENT_ACCESS_DOTS));
  for (size_t i = 0; i < AgentSpacesModel::OverlayPresetCount(); ++i) {
    colour_menu_.AddRadioItem(kColourBase + static_cast<int>(i),
                              AgentSpacesModel::OverlayPresetName(i),
                              /*group_id=*/1);
  }
  model_.AddSubMenu(kColour, l10n_util::GetStringUTF16(IDS_AGENT_ACCESS_COLOUR),
                    &colour_menu_);

  model_.AddSeparator(ui::NORMAL_SEPARATOR);
  model_.AddItem(kCloseStopped,
                 l10n_util::GetStringUTF16(IDS_AGENT_ACCESS_CLOSE_STOPPED));
  model_.AddItem(kCloseAll,
                 l10n_util::GetStringUTF16(IDS_AGENT_ACCESS_CLOSE_ALL));
  model_.SetEnabledAt(
      *model_.GetIndexOfCommandId(kCloseStopped),
      AgentSpacesModel::CountUnpinned(/*only_stopped=*/true) > 0);
  model_.SetEnabledAt(
      *model_.GetIndexOfCommandId(kCloseAll),
      AgentSpacesModel::CountUnpinned(/*only_stopped=*/false) > 0);
}

bool AgentAccessMenu::IsCommandIdChecked(int command_id) const {
  switch (command_id) {
    case kAllowPrograms:
      return AgentSpacesModel::BridgeEnabled();
    case kGlow:
      return AgentSpacesModel::OverlayGlowEnabled();
    case kDots:
      return AgentSpacesModel::OverlayDotsEnabled();
    default:
      break;
  }
  return command_id >= kColourBase &&
         static_cast<size_t>(command_id - kColourBase) ==
             AgentSpacesModel::OverlayPreset();
}

AgentAccessMenu::~AgentAccessMenu() = default;

void AgentAccessMenu::Run(views::View* anchor) {
  runner_ = std::make_unique<views::MenuRunner>(
      &model_, views::MenuRunner::HAS_MNEMONICS);
  runner_->RunMenuAt(anchor->GetWidget(), /*button_controller=*/nullptr,
                     anchor->GetBoundsInScreen(),
                     views::MenuAnchorPosition::kTopRight,
                     ui::mojom::MenuSourceType::kMouse);
}

void AgentAccessMenu::ExecuteCommand(int command_id, int event_flags) {
  if (command_id == kAllowPrograms) {
    AgentSpacesModel::SetBridgeEnabled(!AgentSpacesModel::BridgeEnabled());
  } else if (command_id == kGlow) {
    AgentSpacesModel::SetOverlayGlowEnabled(
        !AgentSpacesModel::OverlayGlowEnabled());
  } else if (command_id == kDots) {
    AgentSpacesModel::SetOverlayDotsEnabled(
        !AgentSpacesModel::OverlayDotsEnabled());
  } else if (command_id == kCloseStopped || command_id == kCloseAll) {
    CloseUnpinnedAgentSpacesAskingFirst(command_id == kCloseStopped,
                                        from_.get());
  } else if (command_id >= kColourBase && command_id < kRevokeBase) {
    const size_t preset = static_cast<size_t>(command_id - kColourBase);
    if (preset < AgentSpacesModel::OverlayPresetCount()) {
      AgentSpacesModel::SetOverlayPreset(preset);
    }
  } else if (command_id >= kStopAskingBase) {
    const size_t i = static_cast<size_t>(command_id - kStopAskingBase);
    if (i < origins_.size()) {
      AgentSpacesModel::StopAskingFor(origins_[i]);
    }
  } else if (command_id >= kRevokeBase) {
    const size_t i = static_cast<size_t>(command_id - kRevokeBase);
    if (i < clients_.size()) {
      AgentSpacesModel::RevokeClient(clients_[i]);
    }
  }
}

}  // namespace workspaces

#endif  // BUILDFLAG(ENABLE_BRAVE_AI_CHAT_AGENT_PROFILE)
