// Copyright (c) 2026 The Brave Authors. All rights reserved.
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this file,
// You can obtain one at https://mozilla.org/MPL/2.0/.

#ifndef BRAVE_BROWSER_AI_CHAT_EXTERNAL_AGENT_TASK_REGISTRY_FACTORY_H_
#define BRAVE_BROWSER_AI_CHAT_EXTERNAL_AGENT_TASK_REGISTRY_FACTORY_H_

#include <memory>

#include "base/no_destructor.h"
#include "chrome/browser/profiles/profile_keyed_service_factory.h"

class Profile;

namespace ai_chat {

class ExternalAgentTaskRegistry;

class ExternalAgentTaskRegistryFactory : public ProfileKeyedServiceFactory {
 public:
  static ExternalAgentTaskRegistryFactory* GetInstance();
  static ExternalAgentTaskRegistry* GetForProfile(Profile* profile);

 private:
  friend class base::NoDestructor<ExternalAgentTaskRegistryFactory>;

  ExternalAgentTaskRegistryFactory();
  ~ExternalAgentTaskRegistryFactory() override;

  std::unique_ptr<KeyedService> BuildServiceInstanceForBrowserContext(
      content::BrowserContext* context) const override;
  bool ServiceIsCreatedWithBrowserContext() const override;
};

}  // namespace ai_chat

#endif  // BRAVE_BROWSER_AI_CHAT_EXTERNAL_AGENT_TASK_REGISTRY_FACTORY_H_
