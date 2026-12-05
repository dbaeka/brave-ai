// Copyright (c) 2026 The Brave Authors. All rights reserved.
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this file,
// You can obtain one at https://mozilla.org/MPL/2.0/.

#include "brave/browser/ai_chat/external_agent_bridge/bridge_service.h"

#include <utility>

#include "base/functional/bind.h"
#include "brave/browser/ai_chat/external_agent_bridge/bridge_prefs.h"
#include "brave/browser/ai_chat/external_agent_task_registry_factory.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "components/prefs/pref_service.h"

#if BUILDFLAG(IS_POSIX)
#include "brave/browser/ai_chat/external_agent_bridge/bridge_server.h"
#endif

namespace ai_chat::external_agent_bridge {

BridgeService::BridgeService(Profile* profile) : profile_(profile) {
  pref_change_registrar_.Init(profile_->GetPrefs());
  pref_change_registrar_.Add(
      prefs::kEnabled, base::BindRepeating(&BridgeService::OnEnabledChanged,
                                           base::Unretained(this)));
  OnEnabledChanged();
}

BridgeService::~BridgeService() = default;

void BridgeService::Shutdown() {
  pref_change_registrar_.RemoveAll();
#if BUILDFLAG(IS_POSIX)
  if (server_) {
    server_->Shutdown();
  }
  server_.reset();
#endif
}

void BridgeService::OnEnabledChanged() {
#if BUILDFLAG(IS_POSIX)
  const bool enabled = profile_->GetPrefs()->GetBoolean(prefs::kEnabled);
  if (!enabled) {
    if (server_) {
      server_->Shutdown();
      server_.reset();
    }
    start_result_.reset();
    return;
  }
  if (server_) {
    return;
  }
  auto* registry = ExternalAgentTaskRegistryFactory::GetForProfile(profile_);
  if (!registry) {
    return;
  }
  start_result_.reset();
  server_ = std::make_unique<BridgeServer>(profile_, registry);
  server_->Start(
      base::BindOnce(&BridgeService::OnStarted, weak_factory_.GetWeakPtr()));
#endif
}

void BridgeService::OnStarted(bool serving) {
  start_result_ = serving;
#if BUILDFLAG(IS_POSIX)
  if (!serving) {
    server_.reset();
  }
#endif
  for (auto& waiter : std::exchange(start_waiters_, {})) {
    std::move(waiter).Run(serving);
  }
}

void BridgeService::RunWhenStartedForTesting(
    base::OnceCallback<void(bool)> callback) {
  if (start_result_) {
    std::move(callback).Run(*start_result_);
    return;
  }
  start_waiters_.push_back(std::move(callback));
}

}  // namespace ai_chat::external_agent_bridge
