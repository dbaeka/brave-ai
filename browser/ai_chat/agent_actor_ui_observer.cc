/* Copyright (c) 2026 The Brave Authors. All rights reserved.
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this file,
 * You can obtain one at https://mozilla.org/MPL/2.0/. */

#include "brave/browser/ai_chat/agent_actor_ui_observer.h"

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/strings/utf_string_conversions.h"
#include "brave/browser/ai_chat/external_agent_task_registry.h"
#include "chrome/browser/actor/ui/actor_ui_tab_controller_interface.h"
#include "components/tabs/public/tab_interface.h"

namespace ai_chat {
namespace {
constexpr size_t kCursorChipMaxLength = 48;
}

AgentActorUiObserver::AgentActorUiObserver(ExternalAgentTaskRegistry* registry)
    : registry_(registry) {
  CHECK(registry_);
  spaces_changed_subscription_ =
      registry_->AddSpacesChangedCallback(base::BindRepeating(
          &AgentActorUiObserver::RefreshCursorChips, base::Unretained(this)));
  RefreshCursorChips();
}

AgentActorUiObserver::~AgentActorUiObserver() = default;

void AgentActorUiObserver::RefreshCursorChips() {
  std::set<tabs::TabHandle> current_tabs;
  for (const auto& space : registry_->GetSpaces()) {
    std::u16string summary;
    if (space.state == ExternalAgentTaskRegistry::SpaceState::kAgentControl) {
      summary = space.action_summary.substr(0, kCursorChipMaxLength);
    }
    const std::string text = base::UTF16ToUTF8(summary);
    for (tabs::TabHandle handle : space.tabs) {
      current_tabs.insert(handle);
      if (tabs::TabInterface* tab = handle.Get()) {
        if (auto* controller =
                actor::ui::ActorUiTabControllerInterface::From(tab)) {
          controller->SetCursorChipText(text);
        }
      }
    }
  }
  for (tabs::TabHandle handle : observed_tabs_) {
    if (current_tabs.contains(handle)) {
      continue;
    }
    if (tabs::TabInterface* tab = handle.Get()) {
      if (auto* controller =
              actor::ui::ActorUiTabControllerInterface::From(tab)) {
        controller->SetCursorChipText("");
      }
    }
  }
  observed_tabs_ = std::move(current_tabs);
}

}  // namespace ai_chat
