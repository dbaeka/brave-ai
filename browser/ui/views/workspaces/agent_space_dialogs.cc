/* Copyright (c) 2026 The Brave Authors. All rights reserved.
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this file,
 * You can obtain one at https://mozilla.org/MPL/2.0/. */

#include "brave/browser/ui/views/workspaces/agent_space_dialogs.h"

#if BUILDFLAG(ENABLE_BRAVE_AI_CHAT_AGENT_PROFILE)
#include <algorithm>
#include <memory>
#include <string>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/task/single_thread_task_runner.h"
#include "brave/browser/ai_chat/external_agent_task_registry.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "components/constrained_window/constrained_window_views.h"
#include "components/grit/brave_components_strings.h"
#include "ui/base/base_window.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/models/dialog_model.h"

namespace workspaces {

namespace {

DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kNameTextfield);

class RenameDelegate : public ui::DialogModelDelegate {
 public:
  explicit RenameDelegate(AgentSpacesModel::Entry entry)
      : entry_(std::move(entry)) {}

  void OnAccepted() {
    std::u16string name(
        dialog_model()->GetTextfieldByUniqueId(kNameTextfield)->text());
    // Cut rather than refuse: the user typed a name, not a violation.
    name.resize(std::min(
        name.size(), ai_chat::ExternalAgentTaskRegistry::kMaxSpaceNameLength));
    // A blank name is ignored by the registry.
    AgentSpacesModel::Rename(entry_, std::move(name));
  }

 private:
  AgentSpacesModel::Entry entry_;
};

// The menu or button that asked belongs to a view the close removes.
void PostClose(AgentSpacesModel::Entry entry) {
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(base::IgnoreResult(&AgentSpacesModel::Close),
                                std::move(entry)));
}

void PostCloseUnpinned(bool only_stopped) {
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&AgentSpacesModel::CloseUnpinned, only_stopped));
}

}  // namespace

void ShowAgentSpaceRenameDialog(const AgentSpacesModel::Entry& entry,
                                BrowserWindowInterface* from) {
  if (!from) {
    return;
  }
  auto delegate = std::make_unique<RenameDelegate>(entry);
  RenameDelegate* delegate_ptr = delegate.get();
  auto model =
      ui::DialogModel::Builder(std::move(delegate))
          .SetTitle(l10n_util::GetStringUTF16(IDS_AGENT_SPACE_RENAME_TITLE))
          .AddTextfield(kNameTextfield,
                        l10n_util::GetStringUTF16(IDS_AGENT_SPACE_RENAME_LABEL),
                        entry.space.name)
          .AddOkButton(
              base::BindOnce(&RenameDelegate::OnAccepted,
                             base::Unretained(delegate_ptr)),
              ui::DialogModel::Button::Params().SetLabel(
                  l10n_util::GetStringUTF16(IDS_AGENT_SPACE_RENAME_OK)))
          .AddCancelButton(base::DoNothing())
          .Build();
  constrained_window::ShowBrowserModal(std::move(model),
                                       from->GetWindow()->GetNativeWindow());
}

void CloseAgentSpaceAskingFirst(const AgentSpacesModel::Entry& entry,
                                BrowserWindowInterface* from) {
  using SpaceState = ai_chat::ExternalAgentTaskRegistry::SpaceState;
  if (entry.space.state == SpaceState::kUserOwned || !from) {
    PostClose(entry);
    return;
  }
  auto model =
      ui::DialogModel::Builder()
          .SetTitle(l10n_util::GetStringFUTF16(
              IDS_AGENT_SPACE_CLOSE_CONFIRM_TITLE, entry.space.name))
          .AddParagraph(ui::DialogModelLabel(
              l10n_util::GetStringUTF16(IDS_AGENT_SPACE_CLOSE_CONFIRM_BODY)))
          .AddOkButton(
              base::BindOnce(&PostClose, entry),
              ui::DialogModel::Button::Params().SetLabel(
                  l10n_util::GetStringUTF16(IDS_AGENT_SPACE_CLOSE_CONFIRM_OK)))
          .AddCancelButton(base::DoNothing())
          .Build();
  constrained_window::ShowBrowserModal(std::move(model),
                                       from->GetWindow()->GetNativeWindow());
}

void CloseUnpinnedAgentSpacesAskingFirst(bool only_stopped,
                                         BrowserWindowInterface* from) {
  // Only closing running spaces stops an agent; the rest closes at once.
  if (only_stopped || !from ||
      AgentSpacesModel::CountUnpinnedAgentDriven() == 0) {
    PostCloseUnpinned(only_stopped);
    return;
  }
  auto model =
      ui::DialogModel::Builder()
          .SetTitle(
              l10n_util::GetStringUTF16(IDS_AGENT_CLOSE_ALL_CONFIRM_TITLE))
          .AddParagraph(ui::DialogModelLabel(
              l10n_util::GetStringUTF16(IDS_AGENT_CLOSE_ALL_CONFIRM_BODY)))
          .AddOkButton(
              base::BindOnce(&PostCloseUnpinned, only_stopped),
              ui::DialogModel::Button::Params().SetLabel(
                  l10n_util::GetStringUTF16(IDS_AGENT_CLOSE_ALL_CONFIRM_OK)))
          .AddCancelButton(base::DoNothing())
          .Build();
  constrained_window::ShowBrowserModal(std::move(model),
                                       from->GetWindow()->GetNativeWindow());
}

}  // namespace workspaces
#endif  // BUILDFLAG(ENABLE_BRAVE_AI_CHAT_AGENT_PROFILE)
