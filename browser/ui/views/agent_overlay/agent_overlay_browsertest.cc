/* Copyright (c) 2026 The Brave Authors. All rights reserved.
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this file,
 * You can obtain one at https://mozilla.org/MPL/2.0/. */

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/run_loop.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/unguessable_token.h"
#include "base/values.h"
#include "brave/browser/ai_chat/ai_chat_agent_profile_helper.h"
#include "brave/browser/ai_chat/external_agent_task_registry.h"
#include "brave/browser/ai_chat/external_agent_task_registry_factory.h"
#include "brave/browser/ui/views/agent_overlay/agent_overlay_prefs.h"
#include "brave/browser/ui/views/agent_overlay/agent_overlay_view.h"
#include "brave/components/ai_chat/core/browser/utils.h"
#include "brave/components/ai_chat/core/common/features.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_keyed_service_factory.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "components/grit/brave_components_strings.h"
#include "components/prefs/pref_service.h"
#include "content/public/test/browser_test.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/events/base_event_utils.h"
#include "ui/events/event.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/vector2d.h"
#include "ui/views/controls/button/label_button.h"
#include "ui/views/controls/label.h"
#include "ui/views/test/button_test_api.h"
#include "ui/views/test/views_test_utils.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/root_view.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace {

AgentOverlayView* FindOverlay(views::View* root) {
  if (auto* overlay = views::AsViewClass<AgentOverlayView>(root)) {
    return overlay;
  }
  for (views::View* child : root->children()) {
    if (auto* overlay = FindOverlay(child)) {
      return overlay;
    }
  }
  return nullptr;
}

views::LabelButton* FindButton(views::View* root, const std::u16string& text) {
  if (auto* button = views::AsViewClass<views::LabelButton>(root);
      button && button->GetText() == text) {
    return button;
  }
  for (views::View* child : root->children()) {
    if (auto* button = FindButton(child, text)) {
      return button;
    }
  }
  return nullptr;
}

bool HasLabel(views::View* root, const std::u16string& text) {
  if (auto* label = views::AsViewClass<views::Label>(root);
      label && label->GetText() == text) {
    return true;
  }
  for (views::View* child : root->children()) {
    if (HasLabel(child, text)) {
      return true;
    }
  }
  return false;
}

void Click(views::Button* button) {
  const ui::MouseEvent event(ui::EventType::kMousePressed, gfx::Point(),
                             gfx::Point(), ui::EventTimeForNow(),
                             ui::EF_LEFT_MOUSE_BUTTON,
                             ui::EF_LEFT_MOUSE_BUTTON);
  views::test::ButtonTestApi(button).NotifyClick(event);
}

class AgentOverlayBrowserTest : public InProcessBrowserTest {
 public:
  AgentOverlayBrowserTest() {
    feature_list_.InitWithFeatures({ai_chat::features::kAIChatAgentProfile},
                                   {});
  }

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    auto* owner_profile = browser()->GetProfile();
    ai_chat::SetUserOptedIn(owner_profile->GetPrefs(), true);
    base::test::TestFuture<BrowserWindowInterface*> future;
    ai_chat::OpenBrowserWindowForAIChatAgentProfileForTesting(
        *owner_profile, future.GetCallback());
    agent_browser_ = future.Take();
    ASSERT_TRUE(agent_browser_);
    agent_profile_ = agent_browser_->GetProfile();
    registry_ = ai_chat::ExternalAgentTaskRegistryFactory::GetForProfile(
        agent_profile_);
    ASSERT_TRUE(registry_);
    actor_service_ =
        actor::ActorKeyedServiceFactory::GetActorKeyedService(agent_profile_);
    ASSERT_TRUE(actor_service_);
  }

  void TearDownOnMainThread() override {
    if (registry_ && !owner_.is_empty()) {
      registry_->Disconnect(owner_);
    }
    InProcessBrowserTest::TearDownOnMainThread();
  }

 protected:
  void CreateTask(std::u16string name) {
    owner_ = base::UnguessableToken::Create();
    task_id_ = registry_->CreateTask(
        owner_, url::Origin::Create(GURL("https://example.test")),
        std::move(name));
    ASSERT_FALSE(task_id_.is_null());
    base::test::TestFuture<tabs::TabHandle> future;
    registry_->CreateTab(owner_, task_id_, future.GetCallback());
    tab_ = future.Take();
    ASSERT_TRUE(tab_.Get());
    // A space is a window of its own.
    space_window_ = tab_.Get()->GetBrowserWindowInterface();
    ASSERT_TRUE(space_window_);
    const int index =
        space_window_->GetTabStripModel()->GetIndexOfTab(tab_.Get());
    ASSERT_NE(index, TabStripModel::kNoTab);
    space_window_->GetTabStripModel()->ActivateTabAt(index);
    base::RunLoop().RunUntilIdle();
  }

  AgentOverlayView* overlay() {
    return space_window_ ? FindOverlay(BrowserView::GetBrowserViewForBrowser(
                               space_window_))
                         : nullptr;
  }

  ai_chat::ExternalAgentTaskRegistry* registry() { return registry_; }
  actor::ActorKeyedService* actor_service() { return actor_service_; }
  actor::TaskId task_id() const { return task_id_; }
  tabs::TabHandle tab() const { return tab_; }
  Profile* agent_profile() const { return agent_profile_; }
  const base::UnguessableToken& owner() const { return owner_; }

 private:
  base::test::ScopedFeatureList feature_list_;
  raw_ptr<BrowserWindowInterface> agent_browser_ = nullptr;
  raw_ptr<BrowserWindowInterface> space_window_ = nullptr;
  raw_ptr<Profile> agent_profile_ = nullptr;
  raw_ptr<ai_chat::ExternalAgentTaskRegistry> registry_ = nullptr;
  raw_ptr<actor::ActorKeyedService> actor_service_ = nullptr;
  base::UnguessableToken owner_;
  actor::TaskId task_id_;
  tabs::TabHandle tab_;
};

IN_PROC_BROWSER_TEST_F(AgentOverlayBrowserTest,
                       ShowsStatusAccentAndActionSummaryAndTakesOver) {
  auto* prefs = agent_profile()->GetPrefs();
  base::ListValue colors;
  colors.Append("#123456");
  prefs->SetList(ai_chat::agent_overlay_prefs::kAgentColors, std::move(colors));
  CreateTask(u"First task");
  ASSERT_TRUE(overlay());
  EXPECT_TRUE(overlay()->GetVisible());
  EXPECT_TRUE(HasLabel(
      overlay(), l10n_util::GetStringUTF16(IDS_AGENT_OVERLAY_AGENT_CONTROL)));
  EXPECT_EQ(overlay()->GetAccentForTesting(), 0x123456);

  ASSERT_TRUE(registry()->SetActionSummary(owner(), task_id(), u"Click Save"));
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(HasLabel(overlay(), u"Click Save"));

  EXPECT_TRUE(overlay()->AreEffectsShownForTesting());
  auto* button = FindButton(
      overlay(), l10n_util::GetStringUTF16(IDS_AGENT_SPACE_TAKE_OVER_BUTTON));
  ASSERT_TRUE(button);
  Click(button);
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(
      HasLabel(overlay(), l10n_util::GetStringUTF16(IDS_AGENT_SPACE_TAKEOVER)));
  EXPECT_FALSE(HasLabel(overlay(), u"Click Save"));
  // The user is in control: no glow, dot grid or activity dots, just the pill.
  EXPECT_TRUE(base::test::RunUntil(
      [&] { return !overlay()->AreEffectsShownForTesting(); }));

  // Handing control back brings them back.
  auto* resume = FindButton(
      overlay(), l10n_util::GetStringUTF16(IDS_AGENT_SPACE_RETURN_BUTTON));
  ASSERT_TRUE(resume);
  Click(resume);
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(HasLabel(
      overlay(), l10n_util::GetStringUTF16(IDS_AGENT_OVERLAY_AGENT_CONTROL)));
  EXPECT_TRUE(overlay()->AreEffectsShownForTesting());
}

IN_PROC_BROWSER_TEST_F(AgentOverlayBrowserTest,
                       FailedResumeShowsRefusedAndStopHidesOverlay) {
  CreateTask(u"First task");
  ASSERT_TRUE(overlay());
  ASSERT_TRUE(registry()->PauseForUser(task_id()));
  base::RunLoop().RunUntilIdle();
  ASSERT_TRUE(overlay());

  actor_service()->StopTask(task_id(),
                            actor::ActorTask::StoppedReason::kStoppedByUser);
  auto* resume = FindButton(
      overlay(), l10n_util::GetStringUTF16(IDS_AGENT_SPACE_RETURN_BUTTON));
  ASSERT_TRUE(resume);
  Click(resume);
  EXPECT_EQ(overlay()->GetStatusForTesting(),
            l10n_util::GetStringUTF16(IDS_AGENT_SPACE_RESUME_REFUSED));
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(overlay()->GetVisible());
  EXPECT_TRUE(tab().Get());
}

IN_PROC_BROWSER_TEST_F(AgentOverlayBrowserTest, StopForUserHidesOverlay) {
  CreateTask(u"First task");
  ASSERT_TRUE(overlay());
  ASSERT_TRUE(registry()->StopForUser(task_id()));
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(overlay()->GetVisible());
  EXPECT_TRUE(tab().Get());
}

// When the agent hands the space over, the pill says why and offers the way
// back; returning clears it.
IN_PROC_BROWSER_TEST_F(AgentOverlayBrowserTest,
                       HandoverShowsWhyTheAgentNeedsYou) {
  CreateTask(u"Login");
  ASSERT_TRUE(
      registry()->RequestHandover(owner(), task_id(), u"Log in to the site"));
  base::RunLoop().RunUntilIdle();
  ASSERT_TRUE(overlay());
  EXPECT_TRUE(HasLabel(overlay(), u"Log in to the site"));
  EXPECT_TRUE(HasLabel(overlay(),
                       l10n_util::GetStringUTF16(IDS_AGENT_SPACE_NEEDS_YOU)));
  auto* resume = FindButton(
      overlay(), l10n_util::GetStringUTF16(IDS_AGENT_SPACE_RETURN_BUTTON));
  ASSERT_TRUE(resume);
  Click(resume);
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(HasLabel(overlay(), u"Log in to the site"));
  EXPECT_TRUE(HasLabel(
      overlay(), l10n_util::GetStringUTF16(IDS_AGENT_OVERLAY_AGENT_CONTROL)));
}

IN_PROC_BROWSER_TEST_F(AgentOverlayBrowserTest, DisabledPrefHidesOverlay) {
  CreateTask(u"First task");
  ASSERT_TRUE(overlay());
  agent_profile()->GetPrefs()->SetBoolean(
      ai_chat::agent_overlay_prefs::kEnabled, false);
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(overlay()->GetVisible());
}

IN_PROC_BROWSER_TEST_F(AgentOverlayBrowserTest,
                       DraggingTheGripMovesThePillAndGlowLetsInputThrough) {
  CreateTask(u"Drag me");
  ASSERT_TRUE(overlay());
  views::Widget* widget = overlay()->GetWidget();
  widget->LayoutRootViewIfNecessary();
  const gfx::Rect pill_before = overlay()->GetPillBoundsForTesting();
  ASSERT_FALSE(pill_before.IsEmpty());

  // Only the pill takes input; the glow and dot grid leave the page usable.
  EXPECT_FALSE(overlay()->HitTestRect(gfx::Rect(2, 2, 1, 1)));
  EXPECT_TRUE(overlay()->HitTestRect(
      gfx::Rect(pill_before.CenterPoint(), gfx::Size(1, 1))));

  views::View* grip = overlay()->GetGripForTesting();
  ASSERT_TRUE(grip);
  gfx::Point start = grip->GetLocalBounds().CenterPoint();
  views::View::ConvertPointToWidget(grip, &start);
  views::View* target = widget->GetRootView()->GetEventHandlerForPoint(start);
  ASSERT_TRUE(target);
  EXPECT_EQ(target, grip) << "press lands on " << target->GetClassName();
  const gfx::Vector2d delta(-120, -60);
  ui::MouseEvent press(ui::EventType::kMousePressed, start, start,
                       ui::EventTimeForNow(), ui::EF_LEFT_MOUSE_BUTTON,
                       ui::EF_LEFT_MOUSE_BUTTON);
  // Widget::OnMouseEvent only starts a drag when the OS reports a button held
  // down, which a synthetic event never satisfies, so go through the root view.
  auto* root_view =
      static_cast<views::internal::RootView*>(widget->GetRootView());
  EXPECT_TRUE(root_view->OnMousePressed(press));
  ui::MouseEvent drag(ui::EventType::kMouseDragged, start + delta,
                      start + delta, ui::EventTimeForNow(),
                      ui::EF_LEFT_MOUSE_BUTTON, 0);
  EXPECT_TRUE(root_view->OnMouseDragged(drag));
  ui::MouseEvent release(ui::EventType::kMouseReleased, start + delta,
                         start + delta, ui::EventTimeForNow(),
                         ui::EF_LEFT_MOUSE_BUTTON, ui::EF_LEFT_MOUSE_BUTTON);
  root_view->OnMouseReleased(release);
  views::test::RunScheduledLayout(widget);

  EXPECT_EQ(overlay()->GetPillBoundsForTesting().origin(),
            pill_before.origin() + delta);
  // The pill keeps its size and the position survives a refresh.
  EXPECT_EQ(overlay()->GetPillBoundsForTesting().size(), pill_before.size());
  ASSERT_TRUE(registry()->SetActionSummary(owner(), task_id(), u"Next step"));
  base::RunLoop().RunUntilIdle();
  views::test::RunScheduledLayout(widget);
  // The extra action line makes the pill taller; it grows upwards from the
  // same bottom edge, so only the dragged x offset is compared.
  EXPECT_EQ(overlay()->GetPillBoundsForTesting().x(),
            pill_before.x() + delta.x());
}

}  // namespace
