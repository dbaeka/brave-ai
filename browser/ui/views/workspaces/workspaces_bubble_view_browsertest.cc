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
#include "brave/browser/ui/views/workspaces/agent_space_context_menu.h"
#include "brave/browser/ui/views/workspaces/agent_space_indicator.h"
#include "brave/browser/ui/views/workspaces/agent_space_menu_row.h"
#include "brave/browser/ui/views/workspaces/agent_spaces_model.h"
#include "brave/browser/ui/views/workspaces/agent_spaces_pane.h"
#include "brave/components/ai_chat/core/browser/utils.h"
#include "brave/components/ai_chat/core/common/features.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_keyed_service_factory.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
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
#include "ui/events/keycodes/keyboard_codes.h"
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
  actor::TaskId AddSpace(std::u16string name,
                         std::u16string client_label = std::u16string()) {
    const auto owner = base::UnguessableToken::Create();
    const auto task = registry_->CreateTask(
        owner, url::Origin::Create(GURL("https://example.com")),
        std::move(name), std::move(client_label));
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

#if BUILDFLAG(ENABLE_BRAVE_AI_CHAT_AGENT_PROFILE)
namespace {

template <typename ViewType>
void CollectDescendants(views::View* view, std::vector<ViewType*>* out) {
  if (auto* match = views::AsViewClass<ViewType>(view)) {
    out->push_back(match);
  }
  for (views::View* child : view->children()) {
    CollectDescendants(child, out);
  }
}

ui::MouseEvent LeftPress() {
  return ui::MouseEvent(ui::EventType::kMousePressed, gfx::Point(5, 5),
                        gfx::Point(5, 5), ui::EventTimeForNow(),
                        ui::EF_LEFT_MOUSE_BUTTON, ui::EF_LEFT_MOUSE_BUTTON);
}

views::LabelButton* FindButton(views::View* root, int message_id) {
  std::vector<views::LabelButton*> buttons;
  CollectDescendants(root, &buttons);
  for (auto* button : buttons) {
    if (button->GetText() == l10n_util::GetStringUTF16(message_id)) {
      return button;
    }
  }
  return nullptr;
}

}  // namespace

// The pane lists every space as a card, lays them out as a grid without
// overlap, and a card's hover controls act on its space.
IN_PROC_BROWSER_TEST_F(AgentSpacesOverviewBrowserTest,
                       PaneListsSpacesAndStopsFromCard) {
  ASSERT_FALSE(AddSpace(u"Task one").is_null());
  ASSERT_FALSE(AddSpace(u"Task two").is_null());
  ASSERT_FALSE(AddSpace(u"Task three").is_null());

  auto* pane = workspaces::AgentSpacesPane::Show(agent_browser_);
  ASSERT_TRUE(pane);
  pane->GetWidget()->LayoutRootViewIfNecessary();
  ASSERT_EQ(pane->CardCountForTesting(), 3u);
  EXPECT_FALSE(pane->GetEmptyStateForTesting()->GetVisible());
  EXPECT_GE(pane->ColumnCountForTesting(), 1);

  // A grid: no card overlaps another, and all sit inside the pane.
  for (size_t i = 0; i < 3; ++i) {
    const gfx::Rect bounds = views::View::ConvertRectToTarget(
        pane->GetCardForTesting(i)->parent(), pane,
        pane->GetCardForTesting(i)->bounds());
    EXPECT_GT(bounds.width(), 0);
    EXPECT_GT(bounds.height(), 0);
    EXPECT_TRUE(pane->GetLocalBounds().Contains(
        gfx::Rect(bounds.x(), bounds.y(), bounds.width(), 1)));
    for (size_t j = i + 1; j < 3; ++j) {
      EXPECT_FALSE(pane->GetCardForTesting(i)->bounds().Intersects(
          pane->GetCardForTesting(j)->bounds()))
          << i << " overlaps " << j;
    }
  }

  auto* card = pane->GetCardForTesting(0);
  views::View* controls = card->GetControlsForTesting();
  EXPECT_FALSE(controls->GetVisible()) << "controls appear on hover only";
  card->SetHoveredForTesting(true);
  EXPECT_TRUE(controls->GetVisible());
  views::Button* stop_button = FindButton(card, IDS_AGENT_SPACE_STOP_BUTTON);
  ASSERT_TRUE(stop_button);
  const int stopped_task_id = card->task_id();
  ClickButton(stop_button);
  base::RunLoop().RunUntilIdle();

  auto spaces = registry_->GetSpaces();
  auto stopped = std::ranges::find_if(spaces, [&](const auto& space) {
    return space.id.value() == stopped_task_id;
  });
  ASSERT_NE(stopped, spaces.end());
  EXPECT_EQ(stopped->state,
            ai_chat::ExternalAgentTaskRegistry::SpaceState::kUserOwned);
  ASSERT_EQ(tabs_.size(), 3u);
  EXPECT_TRUE(
      std::ranges::all_of(tabs_, [](const auto& tab) { return tab.Get(); }));

  // Same card, updated in place: it now reads as stopped and offers nothing
  // to control.
  EXPECT_EQ(pane->CardCountForTesting(), 3u);
  EXPECT_EQ(pane->GetCardForTesting(0), card);
  EXPECT_EQ(card->GetSubtitleForTesting(),
            l10n_util::GetStringUTF16(IDS_AGENT_SPACE_STATUS_STOPPED));
  EXPECT_FALSE(controls->GetVisible());
  pane->Close();
  base::RunLoop().RunUntilIdle();
}

// Clicking a card opens its space and gets the pane out of the way.
IN_PROC_BROWSER_TEST_F(AgentSpacesOverviewBrowserTest,
                       ClickingACardOpensItsSpaceAndClosesThePane) {
  ASSERT_FALSE(AddSpace(u"Task one").is_null());
  ASSERT_FALSE(AddSpace(u"Task two").is_null());
  auto* browser_view = BrowserView::GetBrowserViewForBrowser(agent_browser_);
  const size_t children_before = browser_view->children().size();

  auto* pane = workspaces::AgentSpacesPane::Show(agent_browser_);
  ASSERT_TRUE(pane);
  EXPECT_EQ(browser_view->children().size(), children_before + 1);
  ASSERT_EQ(pane->CardCountForTesting(), 2u);

  auto* card = pane->GetCardForTesting(0);
  const int task_id = card->task_id();
  tabs::TabHandle expected_tab;
  for (const auto& space : registry_->GetSpaces()) {
    if (space.id.value() == task_id) {
      ASSERT_FALSE(space.tabs.empty());
      expected_tab = space.tabs.front();
    }
  }
  // The space lives in a window of its own.
  BrowserWindowInterface* space_window =
      expected_tab.Get()->GetBrowserWindowInterface();
  ASSERT_TRUE(space_window);
  EXPECT_NE(space_window, agent_browser_);

  // Opening it puts it in this window's place: same frame, in front.
  agent_browser_->GetWindow()->SetBounds(gfx::Rect(120, 140, 900, 640));
  const gfx::Rect frame = agent_browser_->GetWindow()->GetBounds();
  EXPECT_TRUE(card->OnMousePressed(LeftPress()));
  EXPECT_EQ(space_window->GetWindow()->GetBounds(), frame);
  EXPECT_EQ(space_window->GetTabStripModel()->GetActiveTab()->GetHandle(),
            expected_tab);
  EXPECT_EQ(workspaces::AgentSpacesPane::Get(agent_browser_), nullptr);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(browser_view->children().size(), children_before);
}

// Escape and the close button close the pane; one pane per window.
IN_PROC_BROWSER_TEST_F(AgentSpacesOverviewBrowserTest,
                       EscapeAndCloseButtonDismissThePane) {
  auto* pane = workspaces::AgentSpacesPane::Show(agent_browser_);
  ASSERT_TRUE(pane);
  EXPECT_EQ(workspaces::AgentSpacesPane::Show(agent_browser_), pane);
  ui::KeyEvent escape(ui::EventType::kKeyPressed, ui::VKEY_ESCAPE, ui::EF_NONE);
  EXPECT_TRUE(pane->OnKeyPressed(escape));
  EXPECT_EQ(workspaces::AgentSpacesPane::Get(agent_browser_), nullptr);
  base::RunLoop().RunUntilIdle();

  pane = workspaces::AgentSpacesPane::Show(agent_browser_);
  ASSERT_TRUE(pane);
  ClickButton(
      views::AsViewClass<views::Button>(pane->GetCloseButtonForTesting()));
  EXPECT_EQ(workspaces::AgentSpacesPane::Get(agent_browser_), nullptr);
  base::RunLoop().RunUntilIdle();
}

// The pane replaces the page area, follows it when the window changes, and
// reflects spaces appearing while it is open.
IN_PROC_BROWSER_TEST_F(AgentSpacesOverviewBrowserTest,
                       PaneFillsContentAreaAndShowsEmptyState) {
  auto* browser_view = BrowserView::GetBrowserViewForBrowser(agent_browser_);
  auto* pane = workspaces::AgentSpacesPane::Show(agent_browser_);
  ASSERT_TRUE(pane);
  pane->GetWidget()->LayoutRootViewIfNecessary();
  auto contents_area = [&] {
    return views::View::ConvertRectToTarget(
        browser_view->contents_container(), browser_view,
        browser_view->contents_container()->GetLocalBounds());
  };
  EXPECT_EQ(pane->bounds(), contents_area());
  EXPECT_TRUE(pane->GetEmptyStateForTesting()->GetVisible());
  EXPECT_EQ(pane->CardCountForTesting(), 0u);

  ASSERT_FALSE(AddSpace(u"Late arrival").is_null());
  EXPECT_FALSE(pane->GetEmptyStateForTesting()->GetVisible());
  EXPECT_EQ(pane->CardCountForTesting(), 1u);

  const gfx::Rect window = browser_view->GetWidget()->GetWindowBoundsInScreen();
  browser_view->GetWidget()->SetBounds(gfx::Rect(
      window.origin(), gfx::Size(window.width() - 120, window.height())));
  browser_view->GetWidget()->LayoutRootViewIfNecessary();
  EXPECT_EQ(pane->bounds(), contents_area());
  pane->Close();
  base::RunLoop().RunUntilIdle();
}

// A space is a window of its own, opened in the background: all of a space's
// tabs share its window, and no two spaces share one. Spaces are not tab
// groups, and the user's own window is left alone.
IN_PROC_BROWSER_TEST_F(AgentSpacesOverviewBrowserTest,
                       EachSpaceHasItsOwnBackgroundWindow) {
  const auto owner = base::UnguessableToken::Create();
  const actor::TaskId task = registry_->CreateTask(
      owner, url::Origin::Create(GURL("https://example.com")), u"Research");
  ASSERT_FALSE(task.is_null());
  std::vector<tabs::TabHandle> research_tabs;
  for (int i = 0; i < 2; ++i) {
    base::test::TestFuture<tabs::TabHandle> future;
    registry_->CreateTab(owner, task, future.GetCallback());
    research_tabs.push_back(future.Take());
    ASSERT_TRUE(research_tabs.back().Get());
  }
  ASSERT_FALSE(AddSpace(u"Other").is_null());
  const tabs::TabHandle other_tab = tabs_.back();

  BrowserWindowInterface* research_window =
      research_tabs[0].Get()->GetBrowserWindowInterface();
  BrowserWindowInterface* other_window =
      other_tab.Get()->GetBrowserWindowInterface();
  ASSERT_TRUE(research_window);
  ASSERT_TRUE(other_window);
  EXPECT_EQ(research_tabs[1].Get()->GetBrowserWindowInterface(),
            research_window);
  EXPECT_EQ(research_window->GetTabStripModel()->count(), 2);
  EXPECT_NE(research_window, other_window);
  EXPECT_NE(research_window, agent_browser_);
  EXPECT_NE(research_window, browser());
  EXPECT_EQ(other_window->GetTabStripModel()->count(), 1);

  // Nothing is grouped: a space is not a tab group.
  for (const auto& tab : research_tabs) {
    TabStripModel* strip = research_window->GetTabStripModel();
    EXPECT_FALSE(strip->GetTabGroupForTab(strip->GetIndexOfTab(tab.Get())));
  }
}

// Opening a space puts its window in the place of the one the user is in;
// "Open in new window" shows it as a separate window next to that one. The
// agent stays in control either way.
IN_PROC_BROWSER_TEST_F(AgentSpacesOverviewBrowserTest,
                       OpeningASpaceTakesThePlaceOfTheCurrentWindow) {
  ASSERT_FALSE(AddSpace(u"Research").is_null());
  const tabs::TabHandle tab = tabs_.back();
  BrowserWindowInterface* space_window = tab.Get()->GetBrowserWindowInterface();
  ASSERT_TRUE(space_window);
  ASSERT_NE(space_window, agent_browser_);

  workspaces::AgentSpacesModel model(base::DoNothing());
  std::optional<workspaces::AgentSpacesModel::Entry> research;
  for (auto& entry : model.GetEntries()) {
    if (entry.space.name == u"Research") {
      research = entry;
    }
  }
  ASSERT_TRUE(research);

  const gfx::Rect frame(60, 80, 1000, 700);
  agent_browser_->GetWindow()->SetBounds(frame);
  ASSERT_TRUE(
      workspaces::AgentSpacesModel::Activate(*research, agent_browser_));
  EXPECT_EQ(space_window->GetWindow()->GetBounds(), frame);

  gfx::Rect beside = frame;
  beside.Offset(workspaces::AgentSpacesModel::kNewWindowOffset,
                workspaces::AgentSpacesModel::kNewWindowOffset);
  ASSERT_TRUE(
      workspaces::AgentSpacesModel::OpenInNewWindow(*research, agent_browser_));
  EXPECT_EQ(space_window->GetWindow()->GetBounds(), beside);
  // The window the user was in is still there, untouched.
  EXPECT_EQ(agent_browser_->GetWindow()->GetBounds(), frame);

  bool found = false;
  for (const auto& space : registry_->GetSpaces()) {
    if (space.name == u"Research") {
      found = true;
      EXPECT_EQ(space.state,
                ai_chat::ExternalAgentTaskRegistry::SpaceState::kAgentControl);
    }
  }
  EXPECT_TRUE(found);
}

// The context menu offers Open and Open in new window, and runs them.
IN_PROC_BROWSER_TEST_F(AgentSpacesOverviewBrowserTest,
                       ContextMenuOpensInTheSameOrANewWindow) {
  ASSERT_FALSE(AddSpace(u"Task one").is_null());
  ASSERT_FALSE(AddSpace(u"Task two").is_null());

  auto* pane = workspaces::AgentSpacesPane::Show(agent_browser_);
  ASSERT_TRUE(pane);
  ASSERT_EQ(pane->CardCountForTesting(), 2u);
  auto* card = pane->GetCardForTesting(1);
  auto menu = card->CreateContextMenuForTesting();
  ASSERT_EQ(menu->model()->GetItemCount(), 2u);
  EXPECT_EQ(menu->model()->GetLabelAt(0),
            l10n_util::GetStringUTF16(IDS_AGENT_SPACE_MENU_OPEN));
  EXPECT_EQ(menu->model()->GetLabelAt(1),
            l10n_util::GetStringUTF16(IDS_AGENT_SPACE_MENU_OPEN_NEW_WINDOW));
  EXPECT_TRUE(menu->model()->IsEnabledAt(0));

  const int task_id = card->task_id();
  tabs::TabHandle expected;
  for (const auto& space : registry_->GetSpaces()) {
    if (space.id.value() == task_id) {
      expected = space.tabs.front();
    }
  }
  BrowserWindowInterface* space_window =
      expected.Get()->GetBrowserWindowInterface();
  agent_browser_->GetWindow()->SetBounds(gfx::Rect(50, 70, 980, 660));
  const gfx::Rect frame = agent_browser_->GetWindow()->GetBounds();

  // Open: the space takes this window's place, and the pane goes away.
  menu->ExecuteCommand(workspaces::AgentSpaceContextMenu::kOpen, 0);
  EXPECT_EQ(space_window->GetWindow()->GetBounds(), frame);
  EXPECT_EQ(space_window->GetTabStripModel()->GetActiveTab()->GetHandle(),
            expected);
  EXPECT_EQ(workspaces::AgentSpacesPane::Get(agent_browser_), nullptr);
  base::RunLoop().RunUntilIdle();

  // Open in new window: beside it instead.
  pane = workspaces::AgentSpacesPane::Show(agent_browser_);
  ASSERT_TRUE(pane);
  menu = pane->GetCardForTesting(1)->CreateContextMenuForTesting();
  menu->ExecuteCommand(workspaces::AgentSpaceContextMenu::kOpenInNewWindow, 0);
  gfx::Rect beside = frame;
  beside.Offset(workspaces::AgentSpacesModel::kNewWindowOffset,
                workspaces::AgentSpacesModel::kNewWindowOffset);
  EXPECT_EQ(space_window->GetWindow()->GetBounds(), beside);
  base::RunLoop().RunUntilIdle();
}

// The toolbar of an AI browsing window says which profile it is, and which
// space the current tab belongs to; other windows get no indicator.
IN_PROC_BROWSER_TEST_F(AgentSpacesOverviewBrowserTest,
                       IndicatorNamesTheProfileAndTheCurrentSpace) {
  EXPECT_FALSE(workspaces::CreateAgentSpaceIndicatorIfNeeded(browser()));
  auto indicator =
      workspaces::CreateAgentSpaceIndicatorIfNeeded(agent_browser_);
  ASSERT_TRUE(indicator);
  auto* indicator_view =
      views::AsViewClass<workspaces::AgentSpaceIndicator>(indicator.get());
  ASSERT_TRUE(indicator_view);

  // A window that is no space's: the profile is named.
  agent_browser_->GetTabStripModel()->ActivateTabAt(0);
  EXPECT_EQ(indicator_view->GetTitleForTesting(),
            l10n_util::GetStringUTF16(IDS_AGENT_PROFILE_DEFAULT_LABEL));
  EXPECT_TRUE(indicator_view->GetProfileForTesting().empty());

  // A space's window: the space is named, with its profile beside it.
  ASSERT_FALSE(AddSpace(u"Work inbox").is_null());
  BrowserWindowInterface* space_window =
      tabs_.back().Get()->GetBrowserWindowInterface();
  ASSERT_TRUE(space_window);
  auto space_indicator =
      workspaces::CreateAgentSpaceIndicatorIfNeeded(space_window);
  ASSERT_TRUE(space_indicator);
  auto* space_indicator_view =
      views::AsViewClass<workspaces::AgentSpaceIndicator>(
          space_indicator.get());
  EXPECT_EQ(space_indicator_view->GetTitleForTesting(), u"Work inbox");
  EXPECT_EQ(space_indicator_view->GetProfileForTesting(),
            l10n_util::GetStringUTF16(IDS_AGENT_PROFILE_DEFAULT_LABEL));

  // Clicking it opens the overview.
  EXPECT_FALSE(workspaces::AgentSpacesPane::Get(agent_browser_));
  ClickButton(indicator_view);
  auto* pane = workspaces::AgentSpacesPane::Get(agent_browser_);
  ASSERT_TRUE(pane);
  pane->Close();
  base::RunLoop().RunUntilIdle();
}

// Columns follow the width, between one and four.
IN_PROC_BROWSER_TEST_F(AgentSpacesOverviewBrowserTest, ColumnsFollowTheWidth) {
  EXPECT_EQ(workspaces::AgentSpacesPane::ColumnsForWidth(200), 1);
  EXPECT_EQ(workspaces::AgentSpacesPane::ColumnsForWidth(700), 2);
  EXPECT_EQ(workspaces::AgentSpacesPane::ColumnsForWidth(1000), 3);
  EXPECT_EQ(workspaces::AgentSpacesPane::ColumnsForWidth(1400), 4);
  EXPECT_EQ(workspaces::AgentSpacesPane::ColumnsForWidth(4000), 4);
}

// A card with an action line must not push its neighbours' rows out of line,
// the line must fit inside the card, and who controls the space is shown.
IN_PROC_BROWSER_TEST_F(AgentSpacesOverviewBrowserTest,
                       CardsKeepTheirRowsAlignedAndNameTheirController) {
  const auto owner = base::UnguessableToken::Create();
  const actor::TaskId with_action = registry_->CreateTask(
      owner, url::Origin::Create(GURL("https://example.com")), u"Has action",
      u"claude-code");
  ASSERT_FALSE(with_action.is_null());
  ASSERT_TRUE(registry_->SetActionSummary(owner, with_action, u"Click Save"));
  ASSERT_FALSE(AddSpace(u"No action").is_null());

  auto* pane = workspaces::AgentSpacesPane::Show(agent_browser_);
  ASSERT_TRUE(pane);
  pane->GetWidget()->LayoutRootViewIfNecessary();
  ASSERT_EQ(pane->CardCountForTesting(), 2u);
  auto* first = pane->GetCardForTesting(0);
  auto* second = pane->GetCardForTesting(1);
  EXPECT_EQ(first->height(), second->height());
  EXPECT_EQ(first->children()[2]->y(), second->children()[2]->y());
  for (auto* card : {first, second}) {
    // Preview, title row and subtitle; the focus ring after them has no size.
    ASSERT_GE(card->children().size(), 3u);
    for (size_t i = 0; i < 3; ++i) {
      views::View* child = card->children()[i];
      EXPECT_LE(child->bounds().bottom(), card->height());
      EXPECT_GT(child->height(), 0);
    }
  }
  const std::u16string subtitle = first->GetSubtitleForTesting();
  EXPECT_NE(subtitle.find(u"Click Save"), std::u16string::npos) << subtitle;
  EXPECT_NE(subtitle.find(u"claude-code"), std::u16string::npos) << subtitle;
  pane->Close();
  base::RunLoop().RunUntilIdle();
}

// The menu lists spaces as compact rows, "Overview" opens the pane in the
// window and dismisses the menu.
IN_PROC_BROWSER_TEST_F(AgentSpacesOverviewBrowserTest,
                       MenuRowsAndOverviewButton) {
  ASSERT_FALSE(AddSpace(u"Task one").is_null());
  ASSERT_FALSE(AddSpace(u"Task two", u"claude-code").is_null());
  ASSERT_FALSE(workspaces::AgentSpacesPane::Get(agent_browser_));

  auto* browser_view = BrowserView::GetBrowserViewForBrowser(agent_browser_);
  auto bubble = std::make_unique<WorkspacesBubbleView>(browser_view, profile_,
                                                       base::DoNothing());
  auto bubble_widget = views::BubbleDialogDelegate::CreateBubble(
      bubble.get(), base::DoNothing());
  bubble_widget->Show();
  std::vector<workspaces::AgentSpaceMenuRow*> rows;
  CollectDescendants(bubble->GetContentsView(), &rows);
  ASSERT_EQ(rows.size(), 2u);
  // Every row is actually inside the menu window, not pushed out of it.
  bubble_widget->LayoutRootViewIfNecessary();
  for (auto* row : rows) {
    EXPECT_GT(row->height(), 0)
        << "widget " << bubble_widget->GetWindowBoundsInScreen().ToString()
        << " contents " << bubble->GetContentsView()->bounds().ToString()
        << " row " << row->bounds().ToString() << " parent "
        << row->parent()->bounds().ToString() << " visible "
        << row->GetVisible();
    EXPECT_TRUE(bubble_widget->GetWindowBoundsInScreen().Contains(
        row->GetBoundsInScreen()))
        << row->GetBoundsInScreen().ToString() << " is outside "
        << bubble_widget->GetWindowBoundsInScreen().ToString();
  }
  EXPECT_NE(rows[1]->GetSubtitleForTesting().find(u"claude-code"),
            std::u16string::npos);
  EXPECT_TRUE(FindButton(rows[0], IDS_AGENT_SPACE_TAKE_OVER_BUTTON));

  views::Button* overview =
      FindButton(bubble->GetContentsView(), IDS_AGENT_OVERVIEW_BUTTON);
  ASSERT_TRUE(overview);
  ClickButton(overview);
  base::RunLoop().RunUntilIdle();
  auto* pane = workspaces::AgentSpacesPane::Get(agent_browser_);
  ASSERT_TRUE(pane);
  EXPECT_TRUE(bubble_widget->IsClosed());
  pane->Close();
  base::RunLoop().RunUntilIdle();
}

// A "Return to agent" the task can no longer honour says so on the row.
IN_PROC_BROWSER_TEST_F(AgentSpacesOverviewBrowserTest,
                       MenuRowExplainsARefusedReturn) {
  const actor::TaskId task = AddSpace(u"Task to complete");
  ASSERT_FALSE(task.is_null());
  ASSERT_TRUE(registry_->PauseForUser(task));

  auto* browser_view = BrowserView::GetBrowserViewForBrowser(agent_browser_);
  auto bubble = std::make_unique<WorkspacesBubbleView>(browser_view, profile_,
                                                       base::DoNothing());
  auto bubble_widget = views::BubbleDialogDelegate::CreateBubble(
      bubble.get(), base::DoNothing());
  bubble_widget->Show();
  std::vector<workspaces::AgentSpaceMenuRow*> rows;
  CollectDescendants(bubble->GetContentsView(), &rows);
  ASSERT_EQ(rows.size(), 1u);
  views::Button* return_button =
      FindButton(rows[0], IDS_AGENT_SPACE_RETURN_BUTTON);
  ASSERT_TRUE(return_button);

  // The menu rebuilds after the click that stops the task, so the row is
  // still there to answer.
  auto* actor_service =
      actor::ActorKeyedServiceFactory::GetActorKeyedService(profile_);
  ASSERT_TRUE(actor_service);
  actor_service->StopTask(task, actor::ActorTask::StoppedReason::kTaskComplete);
  ClickButton(return_button);
  EXPECT_EQ(rows[0]->GetSubtitleForTesting(),
            l10n_util::GetStringUTF16(IDS_AGENT_SPACE_RESUME_REFUSED));
  bubble_widget->CloseNow();
}
#endif

// The bubble renders one WorkspaceRowView per saved workspace.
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
