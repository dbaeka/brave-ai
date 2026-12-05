/* Copyright (c) 2026 The Brave Authors. All rights reserved.
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this file,
 * You can obtain one at https://mozilla.org/MPL/2.0/. */

#include "brave/browser/ui/views/agent_overlay/agent_overlay_prefs.h"

#include <array>
#include <string>
#include <vector>

#include "base/strings/string_number_conversions.h"
#include "base/values.h"
#include "components/prefs/pref_service.h"

namespace ai_chat::agent_overlay_prefs {
namespace {

constexpr std::array<const char*, 3> kAgentDefaults = {"#FA7250", "#FF1893",
                                                       "#A78AFF"};
constexpr std::array<const char*, 2> kUserActionDefaults = {"#FFB020",
                                                            "#FFD54A"};

template <typename Colors>
std::vector<int> ReadDefaultColors(const Colors& defaults) {
  std::vector<int> colors;
  colors.reserve(defaults.size());
  for (const char* value : defaults) {
    int color = 0;
    base::HexStringToInt(std::string(value).substr(1), &color);
    colors.push_back(color);
  }
  return colors;
}

std::vector<int> ReadColors(const PrefService* prefs,
                            const char* pref_name,
                            const auto& defaults) {
  const base::ListValue& values = prefs->GetList(pref_name);
  if (values.empty() || values.size() > 4) {
    return ReadDefaultColors(defaults);
  }

  std::vector<int> colors;
  colors.reserve(values.size());
  for (const auto& value : values) {
    if (!value.is_string()) {
      return ReadDefaultColors(defaults);
    }
    const std::string& text = value.GetString();
    if (text.size() != 7 || text[0] != '#') {
      return ReadDefaultColors(defaults);
    }
    int color = 0;
    if (!base::HexStringToInt(text.substr(1), &color)) {
      return ReadDefaultColors(defaults);
    }
    colors.push_back(color);
  }
  return colors;
}

base::ListValue ToList(const auto& colors) {
  base::ListValue values;
  for (const char* color : colors) {
    values.Append(color);
  }
  return values;
}

}  // namespace

void RegisterProfilePrefs(PrefRegistrySimple* registry) {
  registry->RegisterBooleanPref(kEnabled, true);
  registry->RegisterBooleanPref(kGlowEnabled, true);
  registry->RegisterBooleanPref(kDotsEnabled, true);
  registry->RegisterListPref(kAgentColors, ToList(kAgentDefaults));
  registry->RegisterListPref(kUserActionColors, ToList(kUserActionDefaults));
}

std::vector<int> GetColors(const PrefService* prefs, bool user_action) {
  return user_action ? ReadColors(prefs, kUserActionColors, kUserActionDefaults)
                     : ReadColors(prefs, kAgentColors, kAgentDefaults);
}

}  // namespace ai_chat::agent_overlay_prefs
