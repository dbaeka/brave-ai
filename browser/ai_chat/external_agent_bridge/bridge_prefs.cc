// Copyright (c) 2026 The Brave Authors. All rights reserved.
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this file,
// You can obtain one at https://mozilla.org/MPL/2.0/.

#include "brave/browser/ai_chat/external_agent_bridge/bridge_prefs.h"

namespace ai_chat::external_agent_bridge::prefs {
void RegisterProfilePrefs(PrefRegistrySimple* registry) {
  registry->RegisterBooleanPref(kEnabled, false);
}
}  // namespace ai_chat::external_agent_bridge::prefs
