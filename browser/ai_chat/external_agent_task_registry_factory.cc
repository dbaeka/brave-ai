// Copyright (c) 2026 The Brave Authors. All rights reserved.
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this file,
// You can obtain one at https://mozilla.org/MPL/2.0/.

#include "brave/browser/ai_chat/external_agent_task_registry_factory.h"

#include <memory>

#include "brave/browser/ai_chat/external_agent_task_registry.h"
#include "brave/components/ai_chat/core/common/features.h"
#include "chrome/browser/actor/actor_keyed_service_factory.h"
#include "chrome/browser/profiles/profile.h"

namespace ai_chat {

// static
ExternalAgentTaskRegistryFactory*
ExternalAgentTaskRegistryFactory::GetInstance() {
  static base::NoDestructor<ExternalAgentTaskRegistryFactory> instance;
  return instance.get();
}

// static
ExternalAgentTaskRegistry* ExternalAgentTaskRegistryFactory::GetForProfile(
    Profile* profile) {
  return static_cast<ExternalAgentTaskRegistry*>(
      GetInstance()->GetServiceForBrowserContext(profile, true));
}

ExternalAgentTaskRegistryFactory::ExternalAgentTaskRegistryFactory()
    : ProfileKeyedServiceFactory("ExternalAgentTaskRegistry",
                                 ProfileSelections::BuildForRegularProfile()) {
  DependsOn(actor::ActorKeyedServiceFactory::GetInstance());
}

ExternalAgentTaskRegistryFactory::~ExternalAgentTaskRegistryFactory() = default;

std::unique_ptr<KeyedService>
ExternalAgentTaskRegistryFactory::BuildServiceInstanceForBrowserContext(
    content::BrowserContext* context) const {
  Profile* profile = Profile::FromBrowserContext(context);
  if (!features::IsAIChatAgentProfileEnabled() || !profile->IsAIChatAgent()) {
    return nullptr;
  }
  auto* actor_service =
      actor::ActorKeyedServiceFactory::GetActorKeyedService(profile);
  if (!actor_service) {
    return nullptr;
  }
  return std::make_unique<ExternalAgentTaskRegistry>(profile, actor_service);
}

bool ExternalAgentTaskRegistryFactory::ServiceIsCreatedWithBrowserContext()
    const {
  return true;
}

}  // namespace ai_chat
