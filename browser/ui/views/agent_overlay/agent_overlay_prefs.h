/* Copyright (c) 2026 The Brave Authors. All rights reserved.
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this file,
 * You can obtain one at https://mozilla.org/MPL/2.0/. */

#ifndef BRAVE_BROWSER_UI_VIEWS_AGENT_OVERLAY_AGENT_OVERLAY_PREFS_H_
#define BRAVE_BROWSER_UI_VIEWS_AGENT_OVERLAY_AGENT_OVERLAY_PREFS_H_

#include <vector>

#include "components/prefs/pref_registry_simple.h"

class PrefService;

namespace ai_chat::agent_overlay_prefs {

inline constexpr char kEnabled[] = "brave.ai_chat.agent_overlay.enabled";
inline constexpr char kGlowEnabled[] =
    "brave.ai_chat.agent_overlay.glow_enabled";
inline constexpr char kDotsEnabled[] =
    "brave.ai_chat.agent_overlay.dots_enabled";
inline constexpr char kAgentColors[] =
    "brave.ai_chat.agent_overlay.agent_colors";
inline constexpr char kUserActionColors[] =
    "brave.ai_chat.agent_overlay.user_action_colors";

void RegisterProfilePrefs(PrefRegistrySimple* registry);
std::vector<int> GetColors(const PrefService* prefs, bool user_action);

}  // namespace ai_chat::agent_overlay_prefs

#endif  // BRAVE_BROWSER_UI_VIEWS_AGENT_OVERLAY_AGENT_OVERLAY_PREFS_H_
