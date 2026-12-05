// Copyright (c) 2026 The Brave Authors. All rights reserved.
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this file,
// You can obtain one at https://mozilla.org/MPL/2.0/.

#ifndef BRAVE_BROWSER_AI_CHAT_EXTERNAL_AGENT_BRIDGE_BRIDGE_PREFS_H_
#define BRAVE_BROWSER_AI_CHAT_EXTERNAL_AGENT_BRIDGE_BRIDGE_PREFS_H_

#include "components/prefs/pref_registry_simple.h"

namespace ai_chat::external_agent_bridge::prefs {
inline constexpr char kEnabled[] =
    "brave.ai_chat.external_agent_bridge.enabled";
void RegisterProfilePrefs(PrefRegistrySimple* registry);
}  // namespace ai_chat::external_agent_bridge::prefs

#endif  // BRAVE_BROWSER_AI_CHAT_EXTERNAL_AGENT_BRIDGE_BRIDGE_PREFS_H_
