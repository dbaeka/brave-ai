// Copyright (c) 2026 The Brave Authors. All rights reserved.
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this file,
// You can obtain one at https://mozilla.org/MPL/2.0/.

#include "brave/browser/ai_chat/external_agent_bridge/bridge_prefs.h"

#include <algorithm>

#include "base/values.h"
#include "brave/browser/ai_chat/external_agent_task_registry.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"

namespace ai_chat::external_agent_bridge::prefs {

namespace {

std::vector<std::string> ReadList(const PrefService* prefs, const char* path) {
  std::vector<std::string> out;
  for (const base::Value& value : prefs->GetList(path)) {
    if (const std::string* s = value.GetIfString()) {
      out.push_back(*s);
    }
  }
  return out;
}

bool Contains(const PrefService* prefs,
              const char* path,
              const std::string& entry) {
  for (const base::Value& value : prefs->GetList(path)) {
    if (const std::string* s = value.GetIfString(); s && *s == entry) {
      return true;
    }
  }
  return false;
}

void Add(PrefService* prefs, const char* path, const std::string& entry) {
  if (Contains(prefs, path, entry)) {
    return;
  }
  ScopedListPrefUpdate update(prefs, path);
  update->Append(entry);
}

void Remove(PrefService* prefs, const char* path, const std::string& entry) {
  ScopedListPrefUpdate update(prefs, path);
  update->EraseIf([&](const base::Value& value) {
    const std::string* s = value.GetIfString();
    return s && *s == entry;
  });
}

}  // namespace

void RegisterProfilePrefs(PrefRegistrySimple* registry) {
  registry->RegisterBooleanPref(kEnabled, false);
  registry->RegisterListPref(kAllowedClients);
  registry->RegisterListPref(kAlwaysAskOrigins);
  registry->RegisterListPref(ExternalAgentTaskRegistry::kPinnedSpacesPref);
}

bool IsClientAllowed(const PrefService* prefs, const std::string& client) {
  return Contains(prefs, kAllowedClients, client);
}

void AllowClient(PrefService* prefs, const std::string& client) {
  Add(prefs, kAllowedClients, client);
}

void RevokeClient(PrefService* prefs, const std::string& client) {
  Remove(prefs, kAllowedClients, client);
}

std::vector<std::string> GetAllowedClients(const PrefService* prefs) {
  return ReadList(prefs, kAllowedClients);
}

bool IsAlwaysAsk(const PrefService* prefs, const std::string& origin) {
  return Contains(prefs, kAlwaysAskOrigins, origin);
}

void SetAlwaysAsk(PrefService* prefs, const std::string& origin, bool ask) {
  if (ask) {
    Add(prefs, kAlwaysAskOrigins, origin);
  } else {
    Remove(prefs, kAlwaysAskOrigins, origin);
  }
}

std::vector<std::string> GetAlwaysAskOrigins(const PrefService* prefs) {
  return ReadList(prefs, kAlwaysAskOrigins);
}

}  // namespace ai_chat::external_agent_bridge::prefs
