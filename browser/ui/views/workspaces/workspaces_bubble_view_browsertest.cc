/* Copyright (c) 2026 The Brave Authors. All rights reserved.
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this file,
 * You can obtain one at https://mozilla.org/MPL/2.0/. */

#include "brave/browser/ui/views/workspaces/workspaces_bubble_view.h"

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/test/test_future.h"
#include "base/unguessable_token.h"
#include "brave/components/ai_chat/core/common/buildflags/buildflags.h"
#if BUILDFLAG(ENABLE_BRAVE_AI_CHAT_AGENT_PROFILE)
#include "brave/browser/ai_chat/ai_chat_agent_profile_helper.h"
#include "brave/browser/ai_chat/external_agent_task_registry.h"
#include "brave/browser/ai_chat/external_agent_task_registry_factory.h"
#include "brave/browser/ui/views/workspaces/agent_space_card_view.h"
#include "brave/browser/ui/views/workspaces/agent_spaces_overview_dialog.h"
#include "brave/components/ai_chat/core/browser/utils.h"
#include "brave/components/ai_chat/core/common/features.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_keyed_service_factory.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/chrome_features.h"
#include "components/actor/core/actor_features.h"
#include "components/grit/brave_components_strings.h"
#include "components/tabs/public/tab_interface.h"
#include "ui/views/window/dialog_delegate.h"
#endif
#include "base/strings/utf_string_conversions.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "brave/browser/ui/views/frame/brave_tab_strip_region_view.h"
#include "brave/browser/ui/views/workspaces/workspace_row_view.h"
#include "brave/browser/workspaces/features.h"
#include "brave/browser/workspaces/workspace_metadata.h"
#include "brave/browser/workspaces/workspace_service.h"
#include "brave/browser/workspaces/workspace_service_factory.h"
#include "brave/grit/brave_generated_resources.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/tabs/tab_strip_control_button.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "content/public/test/browser_test.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/events/base_event_utils.h"
#include "ui/events/event.h"
#include "ui/views/controls/button/label_button.h"
#include "ui/views/controls/label.h"
#include "ui/views/test/button_test_api.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/any_widget_observer.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace {

BraveHorizontalTabStripRegionView* GetHorizontalTabStripRegion(
    BrowserWindowInterface* browser) {
  auto* browser_view = BrowserView::GetBrowserViewForBrowser(browser);
  return views::AsViewClass<BraveHorizontalTabStripRegionView>(
      browser_view->tab_strip_view());
}

WorkspaceMetadata MakeMeta(const std::string& name, int windows, int tabs) {
  return {.name = name,
          .modified_at = base::Time::Now(),
          .number_of_windows = windows,
          .number_of_tabs = tabs};
}

template <typename Pred>
bool AnyDescendantMatches(views::View* view, Pred pred) {
  if (pred(view)) {
    return true;
  }
  for (views::View* child : view->children()) {
    if (AnyDescendantMatches(child, pred)) {
      return true;
    }
  }
  return false;
}

template <typename ViewType>
int CountDescendants(views::View* view) {
  int count = views::AsViewClass<ViewType>(view) ? 1 : 0;
  for (views::View* child : view->children()) {
    count += CountDescendants<ViewType>(child);
  }
  return count;
}

void ClickButton(views::Button* button) {
  const ui::MouseEvent event(ui::EventType::kMousePressed, gfx::Point(),
                             gfx::Point(), ui::EventTimeForNow(),
                             ui::EF_LEFT_MOUSE_BUTTON,
                             ui::EF_LEFT_MOUSE_BUTTON);
  views::test::ButtonTestApi(button).NotifyClick(event);
}

}  // namespace

#if BUILDFLAG(ENABLE_BRAVE_AI_CHAT_AGENT_PROFILE)
class AgentSpacesOverviewBrowserTest : public InProcessBrowserTest {
 public:
  AgentSpacesOverviewBrowserTest() {
    feature_list_.InitWithFeatures({ai_chat::features::kAIChatAgentProfile},
                                   {actor::kGlicCrossOriginNavigationGating,
                                    ::features::kGlicConfirmTabClose});
  }

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    ai_chat::SetUserOptedIn(browser()->GetProfile()->GetPrefs(), true);
    base::test::TestFuture<BrowserWindowInterface*> future;
    ai_chat::OpenBrowserWindowForAIChatAgentProfileForTesting(
        *browser()->GetProfile(), future.GetCallback());
    agent_browser_ = future.Take();
    ASSERT_TRUE(agent_browser_);
    profile_ = agent_browser_->GetProfile();
    registry_ =
        ai_chat::ExternalAgentTaskRegistryFactory::GetForProfile(profile_);
    ASSERT_TRUE(registry_);
  }

 protected:
  actor::TaskId AddSpace(std::u16string name) {
    const auto owner = base::UnguessableToken::Create();
    const auto task = registry_->CreateTask(
        owner, url::Origin::Create(GURL("https://example.com")),
        std::move(name));
    if (!task.is_null()) {
      base::test::TestFuture<tabs::TabHandle> future;
      registry_->CreateTab(owner, task, future.GetCallback());
      tabs_.push_back(future.Take());
    }
    return task;
  }

  raw_ptr<Profile> profile_ = nullptr;
  raw_ptr<BrowserWindowInterface> agent_browser_ = nullptr;
  raw_ptr<ai_chat::ExternalAgentTaskRegistry> registry_ = nullptr;
  std::vector<tabs::TabHandle> tabs_;

 private:
  base::test::ScopedFeatureList feature_list_;
};
#endif

class WorkspacesBubbleBrowserTest : public InProcessBrowserTest {
 public:
  WorkspacesBubbleBrowserTest() {
    feature_list_.InitAndEnableFeature(features::kWorkspaces);
  }
  ~WorkspacesBubbleBrowserTest() override = default;

  TabStripControlButton* GetWorkspacesButton() {
    auto* region = GetHorizontalTabStripRegion(browser());
    return region ? region->workspaces_button_for_testing() : nullptr;
  }

  WorkspaceService* GetWorkspaceService() {
    return WorkspaceServiceFactory::GetForProfile(browser()->GetProfile());
  }

  // Clicks the workspaces button and returns the bubble's contents view, or
  // nullptr if no bubble was shown. |location| is the caller's source location
  // so failures in this helper point at the test that called it.
  views::View* OpenBubble(
      const base::Location& location = base::Location::Current()) {
    SCOPED_TRACE(location.ToString());

    views::NamedWidgetShownWaiter waiter(views::test::AnyWidgetTestPasskey{},
                                         WorkspacesBubbleView::kWidgetName);

    auto* button = GetWorkspacesButton();
    // ASSERT_* can't be used here since this helper returns non-void; report a
    // non-fatal failure and bail so the caller sees a null bubble.
    EXPECT_TRUE(button) << "Workspaces button not found in the tab strip";
    if (!button) {
      return nullptr;
    }
    ClickButton(button);

    views::Widget* widget = waiter.WaitIfNeededAndGet();
    if (!widget) {
      return nullptr;
    }
    // The bubble delegate is not a View; its contents live in a separate View
    // installed via SetContentsView().
    return widget->widget_delegate()->GetContentsView();
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

class WorkspacesFeatureDisabledBrowserTest : public InProcessBrowserTest {
 public:
  WorkspacesFeatureDisabledBrowserTest() {
    feature_list_.InitAndDisableFeature(features::kWorkspaces);
  }
  ~WorkspacesFeatureDisabledBrowserTest() override = default;

 private:
  base::test::ScopedFeatureList feature_list_;
};

// No workspaces button is created when the feature is disabled.
IN_PROC_BROWSER_TEST_F(WorkspacesFeatureDisabledBrowserTest,
                       ButtonAbsentWhenDisabled) {
  auto* region = GetHorizontalTabStripRegion(browser());
  ASSERT_TRUE(region);
  EXPECT_EQ(region->workspaces_button_for_testing(), nullptr);
}

// No workspaces button is created for private browsing windows, even when the
// feature is enabled (the button is present in normal windows of the same
// profile, so this verifies the private-window guard specifically).
IN_PROC_BROWSER_TEST_F(WorkspacesBubbleBrowserTest,
                       ButtonAbsentInPrivateBrowsing) {
  // Sanity-check: the normal window already has the button.
  ASSERT_TRUE(GetWorkspacesButton()) << "Workspaces button should exist in a "
                                        "normal window with the feature on";

  auto* incognito_browser = CreateIncognitoBrowser(browser()->GetProfile());
  auto* region = GetHorizontalTabStripRegion(incognito_browser);
  ASSERT_TRUE(region);
  EXPECT_EQ(region->workspaces_button_for_testing(), nullptr);
}

// No workspaces button is created in a guest window, even when the feature is
// enabled. Guest profiles are off-the-record (IsOffTheRecord() == true), so
// they hit the same guard as private browsing windows.
IN_PROC_BROWSER_TEST_F(WorkspacesBubbleBrowserTest, ButtonAbsentInGuest) {
  ASSERT_TRUE(GetWorkspacesButton()) << "Workspaces button should exist in a "
                                        "normal window with the feature on";

  auto* guest_browser = CreateGuestBrowser();
  auto* region = GetHorizontalTabStripRegion(guest_browser);
  ASSERT_TRUE(region);
  EXPECT_EQ(region->workspaces_button_for_testing(), nullptr);
}

// Clicking the workspaces button shows a WorkspacesBubbleView.
IN_PROC_BROWSER_TEST_F(WorkspacesBubbleBrowserTest, BubbleOpensOnClick) {
  EXPECT_TRUE(OpenBubble());
}

// With no saved workspaces, the bubble shows the empty-state title label.
IN_PROC_BROWSER_TEST_F(WorkspacesBubbleBrowserTest, EmptyStateLabelShown) {
  ASSERT_TRUE(GetWorkspaceService());
  ASSERT_TRUE(GetWorkspaceService()->ListWorkspaces().empty());

  auto* bubble = OpenBubble();
  ASSERT_TRUE(bubble);

  const std::u16string expected =
      l10n_util::GetStringUTF16(IDS_WORKSPACES_BUBBLE_EMPTY_TITLE);
  EXPECT_TRUE(
      AnyDescendantMatches(bubble,
                           [&](views::View* v) {
                             auto* label = views::AsViewClass<views::Label>(v);
                             return label && label->GetText() == expected;
                           }))
      << "Expected empty-state label '" << base::UTF16ToUTF8(expected)
      << "' not found among bubble descendants";
}

// The bubble renders one WorkspaceRowView per saved workspace.
#if BUILDFLAG(ENABLE_BRAVE_AI_CHAT_AGENT_PROFILE)
IN_PROC_BROWSER_TEST_F(AgentSpacesOverviewBrowserTest,
                       OverviewTracksSpacesAndStopsFromCard) {
  const actor::TaskId first = AddSpace(u"Task one");
  const actor::TaskId second = AddSpace(u"Task two");
  const actor::TaskId third = AddSpace(u"Task three");
  ASSERT_FALSE(first.is_null());
  ASSERT_FALSE(second.is_null());
  ASSERT_FALSE(third.is_null());

  auto* browser_view = BrowserView::GetBrowserViewForBrowser(agent_browser_);
  ASSERT_TRUE(browser_view);
  auto* widget = workspaces::AgentSpacesOverviewDialog::Show(
      profile_, browser_view->GetNativeWindow());
  ASSERT_TRUE(widget);
  widget->LayoutRootViewIfNecessary();
  views::View* contents = widget->widget_delegate()->GetContentsView();
  ASSERT_TRUE(contents);
  EXPECT_EQ(CountDescendants<workspaces::AgentSpaceCardView>(contents), 3);

  widget->SetBounds(gfx::Rect(0, 0, 800, 650));
  widget->LayoutRootViewIfNecessary();
  std::vector<workspaces::AgentSpaceCardView*> cards;
  auto collect_cards = [&](auto&& self, views::View* view) -> void {
    if (auto* card = views::AsViewClass<workspaces::AgentSpaceCardView>(view)) {
      cards.push_back(card);
    }
    for (views::View* child : view->children()) {
      self(self, child);
    }
  };
  collect_cards(collect_cards, contents);
  ASSERT_EQ(cards.size(), 3u);
  EXPECT_GT(cards[2]->y(), cards[0]->y());

  views::Button* stop_button = nullptr;
  AnyDescendantMatches(cards[0], [&](views::View* view) {
    auto* button = views::AsViewClass<views::LabelButton>(view);
    if (button && button->GetText() ==
                      l10n_util::GetStringUTF16(IDS_AGENT_SPACE_STOP_BUTTON)) {
      stop_button = button;
      return true;
    }
    return false;
  });
  ASSERT_TRUE(stop_button);
  const int stopped_task_id = cards[0]->task_id();
  ClickButton(stop_button);
  base::RunLoop().RunUntilIdle();
  cards.clear();
  collect_cards(collect_cards, contents);
  auto spaces = registry_->GetSpaces();
  auto stopped_space =
      std::ranges::find_if(spaces, [stopped_task_id](const auto& space) {
        return space.id.value() == stopped_task_id;
      });
  ASSERT_NE(stopped_space, spaces.end());
  EXPECT_EQ(stopped_space->state,
            ai_chat::ExternalAgentTaskRegistry::SpaceState::kUserOwned);
  ASSERT_EQ(tabs_.size(), 3u);
  EXPECT_TRUE(
      std::ranges::all_of(tabs_, [](const auto& tab) { return tab.Get(); }));
  auto stopped_card =
      std::ranges::find_if(cards, [stopped_task_id](const auto* card) {
        return card->task_id() == stopped_task_id;
      });
  ASSERT_NE(stopped_card, cards.end());
  EXPECT_TRUE(AnyDescendantMatches(*stopped_card, [&](views::View* view) {
    auto* label = views::AsViewClass<views::Label>(view);
    return label && label->GetText() == l10n_util::GetStringUTF16(
                                            IDS_AGENT_OVERVIEW_STOPPED_CHIP);
  }));
  widget->Close();
  base::RunLoop().RunUntilIdle();
}

IN_PROC_BROWSER_TEST_F(AgentSpacesOverviewBrowserTest,
                       OpenOverviewButtonOpensTheOverviewWindow) {
  ASSERT_FALSE(AddSpace(u"Task one").is_null());
  ASSERT_FALSE(
      workspaces::AgentSpacesOverviewDialog::GetOpenWidgetForTesting());

  auto* browser_view = BrowserView::GetBrowserViewForBrowser(agent_browser_);
  ASSERT_TRUE(browser_view);
  auto bubble = std::make_unique<WorkspacesBubbleView>(browser_view, profile_,
                                                       base::DoNothing());
  auto bubble_widget = views::BubbleDialogDelegate::CreateBubble(
      bubble.get(), base::DoNothing());
  bubble_widget->Show();
  views::LabelButton* overview_button = nullptr;
  AnyDescendantMatches(bubble->GetContentsView(), [&](views::View* view) {
    auto* button = views::AsViewClass<views::LabelButton>(view);
    if (button && button->GetText() ==
                      l10n_util::GetStringUTF16(IDS_AGENT_OVERVIEW_BUTTON)) {
      overview_button = button;
      return true;
    }
    return false;
  });
  ASSERT_TRUE(overview_button);

  ClickButton(overview_button);
  base::RunLoop().RunUntilIdle();
  views::Widget* overview =
      workspaces::AgentSpacesOverviewDialog::GetOpenWidgetForTesting();
  ASSERT_TRUE(overview);
  EXPECT_TRUE(overview->IsVisible());
  EXPECT_EQ(overview->widget_delegate()->GetWindowTitle(),
            l10n_util::GetStringUTF16(IDS_AGENT_OVERVIEW_TITLE));
  overview->Close();
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(
      workspaces::AgentSpacesOverviewDialog::GetOpenWidgetForTesting());
  bubble_widget->CloseNow();
}

IN_PROC_BROWSER_TEST_F(AgentSpacesOverviewBrowserTest,
                       RefusedResumeMessageSurvivesTaskRemoval) {
  const actor::TaskId task = AddSpace(u"Task to complete");
  ASSERT_FALSE(task.is_null());
  ASSERT_TRUE(registry_->PauseForUser(task));

  auto* browser_view = BrowserView::GetBrowserViewForBrowser(agent_browser_);
  ASSERT_TRUE(browser_view);
  auto bubble = std::make_unique<WorkspacesBubbleView>(browser_view, profile_,
                                                       base::DoNothing());
  auto bubble_widget = views::BubbleDialogDelegate::CreateBubble(
      bubble.get(), base::DoNothing());
  bubble_widget->Show();
  auto* contents = bubble->GetContentsView();
  views::LabelButton* return_button = nullptr;
  AnyDescendantMatches(contents, [&](views::View* view) {
    auto* button = views::AsViewClass<views::LabelButton>(view);
    if (button && button->GetText() == l10n_util::GetStringUTF16(
                                           IDS_AGENT_SPACE_RETURN_BUTTON)) {
      return_button = button;
      return true;
    }
    return false;
  });
  ASSERT_TRUE(return_button);

  auto* actor_service =
      actor::ActorKeyedServiceFactory::GetActorKeyedService(profile_);
  ASSERT_TRUE(actor_service);
  actor_service->StopTask(task, actor::ActorTask::StoppedReason::kTaskComplete);
  ClickButton(return_button);
  base::RunLoop().RunUntilIdle();
  const std::u16string refused =
      l10n_util::GetStringUTF16(IDS_AGENT_SPACE_RESUME_REFUSED);
  EXPECT_TRUE(AnyDescendantMatches(contents, [&](views::View* view) {
    auto* label = views::AsViewClass<views::Label>(view);
    return label && label->GetText() == refused;
  }));
  bubble_widget->CloseNow();
}

// A card with an action line must not push its neighbours' status rows out of
// line, and the line itself must fit inside the card.
IN_PROC_BROWSER_TEST_F(AgentSpacesOverviewBrowserTest,
                       CardsInARowKeepTheirStatusRowsAligned) {
  const auto owner = base::UnguessableToken::Create();
  const actor::TaskId with_action = registry_->CreateTask(
      owner, url::Origin::Create(GURL("https://example.com")), u"Has action");
  ASSERT_FALSE(with_action.is_null());
  ASSERT_TRUE(registry_->SetActionSummary(owner, with_action, u"Click Save"));
  ASSERT_FALSE(AddSpace(u"No action").is_null());

  auto* browser_view = BrowserView::GetBrowserViewForBrowser(agent_browser_);
  ASSERT_TRUE(browser_view);
  auto* widget = workspaces::AgentSpacesOverviewDialog::Show(
      profile_, browser_view->GetNativeWindow());
  ASSERT_TRUE(widget);
  widget->LayoutRootViewIfNecessary();

  std::vector<workspaces::AgentSpaceCardView*> cards;
  auto collect = [&](auto&& self, views::View* view) -> void {
    if (auto* card = views::AsViewClass<workspaces::AgentSpaceCardView>(view)) {
      cards.push_back(card);
      return;
    }
    for (views::View* child : view->children()) {
      self(self, child);
    }
  };
  collect(collect, widget->widget_delegate()->GetContentsView());
  ASSERT_EQ(cards.size(), 2u);
  // Child 1 is the status row in every card.
  EXPECT_EQ(cards[0]->children()[1]->y(), cards[1]->children()[1]->y());
  for (auto* card : cards) {
    for (views::View* child : card->children()) {
      EXPECT_LE(child->bounds().bottom(), card->height());
      EXPECT_GT(child->height(), 0);
    }
  }
  widget->CloseNow();
}
#endif

IN_PROC_BROWSER_TEST_F(WorkspacesBubbleBrowserTest, OneRowPerWorkspace) {
  auto* service = GetWorkspaceService();
  ASSERT_TRUE(service);
  service->SaveWorkspaceMetadata(MakeMeta("Alpha", 1, 3));
  service->SaveWorkspaceMetadata(MakeMeta("Beta", 2, 5));

  auto* bubble = OpenBubble();
  ASSERT_TRUE(bubble);

  EXPECT_EQ(CountDescendants<WorkspaceRowView>(bubble), 2)
      << "Bubble should render one WorkspaceRowView per saved workspace";
}
