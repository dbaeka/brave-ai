/* Copyright (c) 2026 The Brave Authors. All rights reserved.
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this file,
 * You can obtain one at https://mozilla.org/MPL/2.0/. */

#include "brave/browser/ui/views/workspaces/agent_new_space_menu.h"

#if BUILDFLAG(ENABLE_BRAVE_AI_CHAT_AGENT_PROFILE)
#include <utility>

#include "base/functional/bind.h"
#include "base/strings/utf_string_conversions.h"
#include "brave/browser/ui/views/workspaces/agent_spaces_model.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "components/grit/brave_components_strings.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/mojom/menu_source_type.mojom.h"
#include "ui/views/controls/menu/menu_runner.h"
#include "ui/views/view.h"
#include "ui/views/widget/widget.h"

namespace workspaces {

AgentNewSpaceMenu::AgentNewSpaceMenu(BrowserWindowInterface* from,
                                     base::RepeatingCallback<void(bool)> done)
    : from_(from ? from->GetWeakPtr() : nullptr),
      done_(std::move(done)),
      slugs_(AgentSpacesModel::ProfileSlugs()) {
  for (size_t i = 0; i < slugs_.size(); ++i) {
    const std::u16string label =
        slugs_[i].empty()
            ? l10n_util::GetStringUTF16(IDS_AGENT_PROFILE_DEFAULT_LABEL)
            : base::UTF8ToUTF16(slugs_[i]);
    model_.AddItem(
        kProfileBase + static_cast<int>(i),
        l10n_util::GetStringFUTF16(IDS_AGENT_NEW_SPACE_IN_PROFILE, label));
  }
}

AgentNewSpaceMenu::~AgentNewSpaceMenu() = default;

void AgentNewSpaceMenu::Run(views::View* anchor) {
  runner_ = std::make_unique<views::MenuRunner>(
      &model_, views::MenuRunner::HAS_MNEMONICS);
  runner_->RunMenuAt(anchor->GetWidget(), /*button_controller=*/nullptr,
                     anchor->GetBoundsInScreen(),
                     views::MenuAnchorPosition::kTopLeft,
                     ui::mojom::MenuSourceType::kMouse);
}

void AgentNewSpaceMenu::ExecuteCommand(int command_id, int event_flags) {
  const size_t i = static_cast<size_t>(command_id - kProfileBase);
  if (i >= slugs_.size()) {
    return;
  }
  AgentSpacesModel::CreateUserSpace(from_.get(), done_, slugs_[i]);
}

}  // namespace workspaces
#endif  // BUILDFLAG(ENABLE_BRAVE_AI_CHAT_AGENT_PROFILE)
