// Copyright (c) 2026 The Brave Authors. All rights reserved.
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this file,
// You can obtain one at https://mozilla.org/MPL/2.0/.

#ifndef BRAVE_BROWSER_AI_CHAT_EXTERNAL_AGENT_BRIDGE_BRIDGE_PREFS_H_
#define BRAVE_BROWSER_AI_CHAT_EXTERNAL_AGENT_BRIDGE_BRIDGE_PREFS_H_

#include <string>
#include <vector>

#include "components/prefs/pref_registry_simple.h"

class PrefService;

namespace ai_chat::external_agent_bridge::prefs {

inline constexpr char kEnabled[] =
    "brave.ai_chat.external_agent_bridge.enabled";
// Names of external programs the user allowed to open spaces.
inline constexpr char kAllowedClients[] =
    "brave.ai_chat.external_agent_bridge.allowed_clients";
// Canonical origins for which the user wants to be asked every time, even for
// an allowed program.
inline constexpr char kAlwaysAskOrigins[] =
    "brave.ai_chat.external_agent_bridge.always_ask_origins";

void RegisterProfilePrefs(PrefRegistrySimple* registry);

// Access is granted to a program, not to a site: an allowed program opens
// spaces without a prompt, except on sites the user listed as "always ask".
bool IsClientAllowed(const PrefService* prefs, const std::string& client);
void AllowClient(PrefService* prefs, const std::string& client);
void RevokeClient(PrefService* prefs, const std::string& client);
std::vector<std::string> GetAllowedClients(const PrefService* prefs);

bool IsAlwaysAsk(const PrefService* prefs, const std::string& origin);
void SetAlwaysAsk(PrefService* prefs, const std::string& origin, bool ask);
std::vector<std::string> GetAlwaysAskOrigins(const PrefService* prefs);

}  // namespace ai_chat::external_agent_bridge::prefs

#endif  // BRAVE_BROWSER_AI_CHAT_EXTERNAL_AGENT_BRIDGE_BRIDGE_PREFS_H_
