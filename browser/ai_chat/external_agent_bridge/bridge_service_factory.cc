// Copyright (c) 2026 The Brave Authors. All rights reserved.
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this file,
// You can obtain one at https://mozilla.org/MPL/2.0/.

#include "brave/browser/ai_chat/external_agent_bridge/bridge_service_factory.h"

#include <memory>
#include <optional>
#include <string>

#include "brave/browser/ai_chat/external_agent_bridge/bridge_service.h"
#include "brave/browser/ai_chat/external_agent_task_registry_factory.h"
#include "brave/components/ai_chat/core/common/features.h"
#include "brave/components/constants/ai_chat_agent_profile.h"
#include "chrome/browser/profiles/profile.h"

namespace ai_chat::external_agent_bridge {
BridgeServiceFactory* BridgeServiceFactory::GetInstance() {
  static base::NoDestructor<BridgeServiceFactory> instance;
  return instance.get();
}
BridgeService* BridgeServiceFactory::GetForProfile(Profile* profile) {
  return static_cast<BridgeService*>(
      GetInstance()->GetServiceForBrowserContext(profile, true));
}
BridgeServiceFactory::BridgeServiceFactory()
    : ProfileKeyedServiceFactory("ExternalAgentBridge",
                                 ProfileSelections::BuildForRegularProfile()) {
  DependsOn(ExternalAgentTaskRegistryFactory::GetInstance());
}
BridgeServiceFactory::~BridgeServiceFactory() = default;
std::unique_ptr<KeyedService>
BridgeServiceFactory::BuildServiceInstanceForBrowserContext(
    content::BrowserContext* context) const {
  Profile* profile = Profile::FromBrowserContext(context);
  if (!features::IsAIChatAgentProfileEnabled() || !profile->IsAIChatAgent()) {
    return nullptr;
  }
  // One bridge serves every isolated agent profile; it is hosted by the
  // default one and routes spaces to the others.
  std::optional<std::string> slug =
      brave::GetAIChatAgentProfileSlug(profile->GetPath());
  if (!slug || !slug->empty()) {
    return nullptr;
  }
  return std::make_unique<BridgeService>(profile);
}
bool BridgeServiceFactory::ServiceIsCreatedWithBrowserContext() const {
  return true;
}
}  // namespace ai_chat::external_agent_bridge
