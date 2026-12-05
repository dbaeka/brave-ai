// Copyright (c) 2026 The Brave Authors. All rights reserved.
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this file,
// You can obtain one at https://mozilla.org/MPL/2.0/.

#ifndef BRAVE_BROWSER_AI_CHAT_EXTERNAL_AGENT_BRIDGE_BRIDGE_SERVICE_H_
#define BRAVE_BROWSER_AI_CHAT_EXTERNAL_AGENT_BRIDGE_BRIDGE_SERVICE_H_

#include <memory>
#include <optional>
#include <vector>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "build/build_config.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/prefs/pref_change_registrar.h"

class Profile;

namespace ai_chat::external_agent_bridge {

class BridgeServer;

// Runs the bridge server for the agent profile while the
// brave.ai_chat.external_agent_bridge.enabled pref is on, and stops it when
// the pref is turned off. Off by default.
class BridgeService : public KeyedService {
 public:
  explicit BridgeService(Profile* profile);
  BridgeService(const BridgeService&) = delete;
  BridgeService& operator=(const BridgeService&) = delete;
  ~BridgeService() override;

  void Shutdown() override;

#if BUILDFLAG(IS_POSIX)
  BridgeServer* server_for_testing() { return server_.get(); }
#endif
  // Runs `callback` with whether the server is serving: immediately if the
  // outcome of the current start is known, otherwise when it is.
  void RunWhenStartedForTesting(base::OnceCallback<void(bool)> callback);

 private:
  void OnEnabledChanged();
  void OnStarted(bool serving);

  raw_ptr<Profile> profile_;
  PrefChangeRegistrar pref_change_registrar_;
#if BUILDFLAG(IS_POSIX)
  std::unique_ptr<BridgeServer> server_;
#endif
  std::optional<bool> start_result_;
  std::vector<base::OnceCallback<void(bool)>> start_waiters_;
  base::WeakPtrFactory<BridgeService> weak_factory_{this};
};

}  // namespace ai_chat::external_agent_bridge

#endif  // BRAVE_BROWSER_AI_CHAT_EXTERNAL_AGENT_BRIDGE_BRIDGE_SERVICE_H_
