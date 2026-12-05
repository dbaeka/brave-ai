/* Copyright (c) 2026 The Brave Authors. All rights reserved.
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this file,
 * You can obtain one at https://mozilla.org/MPL/2.0/. */

#include "base/memory/raw_ptr.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/unguessable_token.h"
#include "brave/browser/ai_chat/agent_actor_ui_observer_factory.h"
#include "brave/browser/ai_chat/ai_chat_agent_profile_helper.h"
#include "brave/browser/ai_chat/external_agent_task_registry.h"
#include "brave/browser/ai_chat/external_agent_task_registry_factory.h"
#include "brave/components/ai_chat/core/browser/utils.h"
#include "brave/components/ai_chat/core/common/features.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_keyed_service_factory.h"
#include "chrome/browser/actor/ui/actor_ui_tab_controller_interface.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "components/actor/core/task_id.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/test/browser_test.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace ai_chat {

class AgentActorUiBrowserTest : public InProcessBrowserTest {
 public:
  AgentActorUiBrowserTest() {
    scoped_feature_list_.InitAndEnableFeature(features::kAIChatAgentProfile);
  }

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    SetUserOptedIn(browser()->GetProfile()->GetPrefs(), true);
    base::test::TestFuture<BrowserWindowInterface*> future;
    OpenBrowserWindowForAIChatAgentProfileForTesting(*browser()->GetProfile(),
                                                     future.GetCallback());
    agent_window_ = future.Get();
    ASSERT_TRUE(agent_window_);
  }

 protected:
  Profile* GetAgentProfile() const { return agent_window_->GetProfile(); }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  raw_ptr<BrowserWindowInterface> agent_window_ = nullptr;
};

IN_PROC_BROWSER_TEST_F(AgentActorUiBrowserTest,
                       CursorChipTracksRegistryActionSummary) {
  auto* registry =
      ExternalAgentTaskRegistryFactory::GetForProfile(GetAgentProfile());
  ASSERT_TRUE(registry);
  ASSERT_TRUE(AgentActorUiObserverFactory::GetForProfile(GetAgentProfile()));
  const auto owner = base::UnguessableToken::Create();
  const GURL url("https://example.com/");
  const actor::TaskId task = registry->CreateTask(
      owner, url::Origin::Create(url), u"Cursor chip test");
  ASSERT_FALSE(task.is_null());

  base::test::TestFuture<tabs::TabHandle> future;
  registry->CreateTab(owner, task, future.GetCallback());
  const tabs::TabHandle handle = future.Get();
  ASSERT_TRUE(handle.Get());
  auto* controller =
      actor::ui::ActorUiTabControllerInterface::From(handle.Get());
  ASSERT_TRUE(controller);

  ASSERT_TRUE(registry->SetActionSummary(owner, task, u"Open settings"));
  EXPECT_EQ(controller->GetCursorChipText(), "Open settings");
  ASSERT_TRUE(registry->SetActionSummary(owner, task, u""));
  EXPECT_TRUE(controller->GetCursorChipText().empty());
}

}  // namespace ai_chat
