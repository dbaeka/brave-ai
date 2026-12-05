/* Copyright (c) 2026 The Brave Authors. All rights reserved.
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this file,
 * You can obtain one at https://mozilla.org/MPL/2.0/. */

#ifndef BRAVE_BROWSER_AI_CHAT_AGENT_ACTOR_UI_OBSERVER_H_
#define BRAVE_BROWSER_AI_CHAT_AGENT_ACTOR_UI_OBSERVER_H_

#include <set>

#include "base/callback_list.h"
#include "base/memory/raw_ptr.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/tabs/public/tab_interface.h"

namespace ai_chat {
class ExternalAgentTaskRegistry;

class AgentActorUiObserver : public KeyedService {
 public:
  explicit AgentActorUiObserver(ExternalAgentTaskRegistry* registry);
  ~AgentActorUiObserver() override;

 private:
  void RefreshCursorChips();

  raw_ptr<ExternalAgentTaskRegistry> registry_;
  std::set<tabs::TabHandle> observed_tabs_;
  base::CallbackListSubscription spaces_changed_subscription_;
};
}  // namespace ai_chat

#endif  // BRAVE_BROWSER_AI_CHAT_AGENT_ACTOR_UI_OBSERVER_H_
