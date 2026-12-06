// Copyright (c) 2026 The Brave Authors. All rights reserved.
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this file,
// You can obtain one at https://mozilla.org/MPL/2.0/.

#include "brave/browser/ui/views/workspaces/agent_access_menu.h"

#if BUILDFLAG(ENABLE_BRAVE_AI_CHAT_AGENT_PROFILE)

#include "base/strings/utf_string_conversions.h"
#include "brave/browser/ui/views/workspaces/agent_spaces_model.h"
#include "components/grit/brave_components_strings.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/mojom/menu_source_type.mojom.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/controls/menu/menu_runner.h"
#include "ui/views/view.h"
#include "ui/views/widget/widget.h"

namespace workspaces {

AgentAccessMenu::AgentAccessMenu()
    : clients_(AgentSpacesModel::AllowedClients()),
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
  if (command_id >= kStopAskingBase) {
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
