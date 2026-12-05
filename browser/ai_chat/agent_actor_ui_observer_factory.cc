/* Copyright (c) 2026 The Brave Authors. All rights reserved.
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this file,
 * You can obtain one at https://mozilla.org/MPL/2.0/. */

#include "brave/browser/ai_chat/agent_actor_ui_observer_factory.h"

#include <memory>

#include "brave/browser/ai_chat/agent_actor_ui_observer.h"
#include "brave/browser/ai_chat/external_agent_task_registry_factory.h"
#include "brave/components/ai_chat/core/common/features.h"
#include "chrome/browser/profiles/profile.h"

namespace ai_chat {

AgentActorUiObserverFactory* AgentActorUiObserverFactory::GetInstance() {
  static base::NoDestructor<AgentActorUiObserverFactory> instance;
  return instance.get();
}

AgentActorUiObserver* AgentActorUiObserverFactory::GetForProfile(
    Profile* profile) {
  return static_cast<AgentActorUiObserver*>(
      GetInstance()->GetServiceForBrowserContext(profile, true));
}

AgentActorUiObserverFactory::AgentActorUiObserverFactory()
    : ProfileKeyedServiceFactory("AgentActorUiObserver",
                                 ProfileSelections::BuildForRegularProfile()) {
  DependsOn(ExternalAgentTaskRegistryFactory::GetInstance());
}

AgentActorUiObserverFactory::~AgentActorUiObserverFactory() = default;

std::unique_ptr<KeyedService>
AgentActorUiObserverFactory::BuildServiceInstanceForBrowserContext(
    content::BrowserContext* context) const {
  Profile* profile = Profile::FromBrowserContext(context);
  if (!features::IsAIChatAgentProfileEnabled() || !profile->IsAIChatAgent()) {
    return nullptr;
  }
  auto* registry = ExternalAgentTaskRegistryFactory::GetForProfile(profile);
  return registry ? std::make_unique<AgentActorUiObserver>(registry) : nullptr;
}

bool AgentActorUiObserverFactory::ServiceIsCreatedWithBrowserContext() const {
  return true;
}

}  // namespace ai_chat
