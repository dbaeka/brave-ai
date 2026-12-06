/* Copyright (c) 2026 The Brave Authors. All rights reserved.
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this file,
 * You can obtain one at https://mozilla.org/MPL/2.0/. */

#include "brave/browser/ui/views/workspaces/workspaces_bubble_view.h"

#include <algorithm>
#include <array>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "base/environment.h"
#include "base/files/file_util.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/ref_counted_memory.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/test_future.h"
#include "base/threading/thread_restrictions.h"
#include "base/unguessable_token.h"
#include "brave/components/ai_chat/core/common/buildflags/buildflags.h"
#include "content/public/test/browser_test_utils.h"
#include "net/base/filename_util.h"
#include "ui/snapshot/snapshot.h"
#if BUILDFLAG(ENABLE_BRAVE_AI_CHAT_AGENT_PROFILE)
#include "base/values.h"
#include "brave/browser/ai_chat/ai_chat_agent_profile_helper.h"
#include "brave/browser/ai_chat/external_agent_bridge/bridge_prefs.h"
#include "brave/browser/ai_chat/external_agent_task_registry.h"
#include "brave/browser/ai_chat/external_agent_task_registry_factory.h"
#include "brave/browser/ui/views/agent_overlay/agent_overlay_prefs.h"
#include "brave/browser/ui/views/workspaces/agent_access_menu.h"
#include "brave/browser/ui/views/workspaces/agent_space_card_view.h"
#include "brave/browser/ui/views/workspaces/agent_space_context_menu.h"
#include "brave/browser/ui/views/workspaces/agent_space_dialogs.h"
#include "brave/browser/ui/views/workspaces/agent_space_indicator.h"
#include "brave/browser/ui/views/workspaces/agent_space_menu_row.h"
#include "brave/browser/ui/views/workspaces/agent_spaces_badge.h"
#include "brave/browser/ui/views/workspaces/agent_spaces_model.h"
#include "brave/browser/ui/views/workspaces/agent_spaces_pane.h"
#include "brave/components/ai_chat/core/browser/utils.h"
#include "brave/components/ai_chat/core/common/features.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_keyed_service_factory.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/prefs/session_startup_pref.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/navigator/browser_navigator.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/pref_names.h"
#include "components/actor/core/actor_features.h"
#include "components/grit/brave_components_strings.h"
#include "components/prefs/pref_service.h"
#include "components/tabs/public/tab_interface.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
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
#include "ui/views/controls/button/md_text_button.h"
#include "ui/views/controls/label.h"
#include "ui/views/test/button_test_api.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/any_widget_observer.h"
#include "ui/views/widget/root_view.h"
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
    last_owner_ = owner;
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
  base::UnguessableToken last_owner_;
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

  // A space works in the background: its window is not shown until it is
  // opened, so it cannot interrupt what the user is doing.
  EXPECT_FALSE(research_window->GetWindow()->IsVisible());
  EXPECT_FALSE(other_window->GetWindow()->IsVisible());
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
  // Open, Open in new window, a separator, Pin, Rename, Close, a separator, and
  // the "ask every time" check.
  ASSERT_EQ(menu->model()->GetItemCount(), 8u);
  EXPECT_EQ(menu->model()->GetLabelAt(0),
            l10n_util::GetStringUTF16(IDS_AGENT_SPACE_MENU_OPEN));
  EXPECT_EQ(menu->model()->GetLabelAt(1),
            l10n_util::GetStringUTF16(IDS_AGENT_SPACE_MENU_OPEN_NEW_WINDOW));
  EXPECT_TRUE(menu->model()->IsEnabledAt(0));
  EXPECT_EQ(menu->model()->GetLabelAt(3),
            l10n_util::GetStringUTF16(IDS_AGENT_SPACE_MENU_PIN));
  EXPECT_FALSE(menu->model()->IsItemCheckedAt(3));
  EXPECT_EQ(menu->model()->GetLabelAt(4),
            l10n_util::GetStringUTF16(IDS_AGENT_SPACE_MENU_RENAME));
  EXPECT_EQ(menu->model()->GetLabelAt(5),
            l10n_util::GetStringUTF16(IDS_AGENT_SPACE_MENU_CLOSE));
  EXPECT_FALSE(menu->model()->IsItemCheckedAt(7));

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

// The Spaces button of the user's own window turns into a numbered circle
// while agents have spaces, to a warning while one of them waits for the user,
// and still opens the menu; handing the space back puts its window out of
// sight again.
IN_PROC_BROWSER_TEST_F(AgentSpacesOverviewBrowserTest,
                       SpacesButtonBecomesANumberedCircleInAnyWindow) {
  auto* region = GetHorizontalTabStripRegion(browser());
  ASSERT_TRUE(region);
  auto* button = region->workspaces_button_for_testing();
  ASSERT_TRUE(button) << "Every normal window has the Spaces button.";
  workspaces::AgentSpacesBadge* badge = nullptr;
  for (views::View* child : button->children()) {
    if (auto* found = views::AsViewClass<workspaces::AgentSpacesBadge>(child)) {
      badge = found;
    }
  }
  ASSERT_TRUE(badge);
  EXPECT_FALSE(badge->GetVisible()) << "No spaces: just the Spaces button.";
  EXPECT_TRUE(badge->GetCountTextForTesting().empty());

  const actor::TaskId task = AddSpace(u"Login needed");
  ASSERT_FALSE(task.is_null());
  EXPECT_TRUE(badge->GetVisible()) << "The button turns into the number.";
  EXPECT_EQ(badge->GetCountTextForTesting(), u"1");
  EXPECT_FALSE(badge->NeedsAttentionForTesting());
  EXPECT_EQ(badge->bounds(), gfx::Rect(button->size()))
      << "It covers the button's icon.";
  const actor::TaskId second = AddSpace(u"Second");
  ASSERT_FALSE(second.is_null());
  EXPECT_EQ(badge->GetCountTextForTesting(), u"2");

  // One of them needs the user: the number turns to a warning.
  ASSERT_TRUE(registry_->RequestHandover(last_owner_, second, u"Log in"));
  EXPECT_TRUE(badge->NeedsAttentionForTesting());
  workspaces::AgentSpacesModel model(base::DoNothing());
  std::optional<workspaces::AgentSpacesModel::Entry> waiting;
  for (auto& entry : model.GetEntries()) {
    if (entry.space.id == second) {
      waiting = entry;
    }
  }
  ASSERT_TRUE(waiting);
  EXPECT_TRUE(waiting->NeedsAttention());
  EXPECT_NE(waiting->StatusText().find(u"Log in"), std::u16string::npos);

  // The button still works from the user's own window: its menu lists the
  // spaces (clicking the numbered circle used to have nothing to open).
  {
    views::NamedWidgetShownWaiter waiter(views::test::AnyWidgetTestPasskey{},
                                         WorkspacesBubbleView::kWidgetName);
    ClickButton(button);
    views::Widget* menu = waiter.WaitIfNeededAndGet();
    ASSERT_TRUE(menu);
    EXPECT_EQ(CountDescendants<workspaces::AgentSpaceMenuRow>(
                  menu->widget_delegate()->GetContentsView()),
              2);
    menu->CloseNow();
  }

  // The user opens the space, logs in, and hands it back.
  ASSERT_TRUE(workspaces::AgentSpacesModel::Activate(*waiting, browser()));
  BrowserWindowInterface* space_window =
      tabs_.back().Get()->GetBrowserWindowInterface();
  EXPECT_TRUE(space_window->GetWindow()->IsVisible());
  ASSERT_TRUE(registry_->ResumeFromUser(second));
  EXPECT_FALSE(badge->NeedsAttentionForTesting());
  EXPECT_EQ(badge->GetCountTextForTesting(), u"2");
}

// The access menu lists the programs that may use AI browsing and the sites
// that always ask, and each entry takes its access away.
IN_PROC_BROWSER_TEST_F(AgentSpacesOverviewBrowserTest,
                       AccessMenuRevokesProgramsAndStopsAsking) {
  {
    workspaces::AgentAccessMenu empty;
    // "No program has access" comes first and is disabled; the settings and
    // the bulk actions follow.
    EXPECT_FALSE(empty.model()->IsEnabledAt(0));
    EXPECT_FALSE(empty.model()->GetIndexOfCommandId(
        workspaces::AgentAccessMenu::kRevokeBase));
    EXPECT_FALSE(empty.model()->GetIndexOfCommandId(
        workspaces::AgentAccessMenu::kStopAskingBase));
  }
  PrefService* prefs = profile_->GetPrefs();
  ai_chat::external_agent_bridge::prefs::AllowClient(prefs, "claude-code");
  ai_chat::external_agent_bridge::prefs::SetAlwaysAsk(
      prefs, "https://bank.example", true);
  workspaces::AgentAccessMenu menu;
  // One program and one site, each an action that takes the access away.
  EXPECT_TRUE(menu.model()->GetIndexOfCommandId(
      workspaces::AgentAccessMenu::kRevokeBase));
  EXPECT_TRUE(menu.model()->GetIndexOfCommandId(
      workspaces::AgentAccessMenu::kStopAskingBase));
  menu.ExecuteCommand(workspaces::AgentAccessMenu::kRevokeBase, 0);
  EXPECT_FALSE(ai_chat::external_agent_bridge::prefs::IsClientAllowed(
      prefs, "claude-code"));
  menu.ExecuteCommand(workspaces::AgentAccessMenu::kStopAskingBase, 0);
  EXPECT_FALSE(ai_chat::external_agent_bridge::prefs::IsAlwaysAsk(
      prefs, "https://bank.example"));
}

// "Ask me every time" in a space's menu marks its site, and shows as checked.
IN_PROC_BROWSER_TEST_F(AgentSpacesOverviewBrowserTest,
                       ContextMenuMarksASiteToAlwaysAsk) {
  ASSERT_FALSE(AddSpace(u"Shop").is_null());
  workspaces::AgentSpacesModel model(base::DoNothing());
  const auto entry = model.GetEntries()[0];
  workspaces::AgentSpaceContextMenu menu(entry, agent_browser_,
                                         base::DoNothing());
  EXPECT_FALSE(
      menu.IsCommandIdChecked(workspaces::AgentSpaceContextMenu::kAlwaysAsk));
  menu.ExecuteCommand(workspaces::AgentSpaceContextMenu::kAlwaysAsk, 0);
  EXPECT_TRUE(
      menu.IsCommandIdChecked(workspaces::AgentSpaceContextMenu::kAlwaysAsk));
  EXPECT_TRUE(ai_chat::external_agent_bridge::prefs::IsAlwaysAsk(
      profile_->GetPrefs(), "https://example.com"));
  menu.ExecuteCommand(workspaces::AgentSpaceContextMenu::kAlwaysAsk, 0);
  EXPECT_FALSE(
      menu.IsCommandIdChecked(workspaces::AgentSpaceContextMenu::kAlwaysAsk));
}

// Opening a space swaps it in for the window the user is in, so there is one
// window at a time: theirs comes back with Back, when the space is stopped,
// and when the space's window closes (not when the agent gets control again).
IN_PROC_BROWSER_TEST_F(AgentSpacesOverviewBrowserTest,
                       OpeningASpaceSwapsItInForTheUsersWindow) {
  const actor::TaskId task = AddSpace(u"Research");
  ASSERT_FALSE(task.is_null());
  workspaces::AgentSpacesModel model(base::DoNothing());
  const auto entry = model.GetEntries()[0];
  BrowserWindowInterface* space_window =
      tabs_.back().Get()->GetBrowserWindowInterface();
  ASSERT_TRUE(browser()->GetWindow()->IsVisible());
  EXPECT_FALSE(workspaces::AgentSpacesModel::CanGoBack(space_window));

  ASSERT_TRUE(workspaces::AgentSpacesModel::Activate(entry, browser()));
  EXPECT_TRUE(space_window->GetWindow()->IsVisible());
  EXPECT_FALSE(browser()->GetWindow()->IsVisible())
      << "One window at a time: the user's own is put away.";
  EXPECT_TRUE(workspaces::AgentSpacesModel::CanGoBack(space_window));

  // Back to my window: theirs is shown, the space goes on in the background.
  ASSERT_TRUE(workspaces::AgentSpacesModel::GoBack(space_window));
  EXPECT_TRUE(browser()->GetWindow()->IsVisible());
  EXPECT_FALSE(space_window->GetWindow()->IsVisible());
  EXPECT_FALSE(workspaces::AgentSpacesModel::CanGoBack(space_window));

  // Returning control to the agent does NOT send the user away: they stay in
  // the space and watch, and leave with Back to my window when they choose.
  ASSERT_TRUE(workspaces::AgentSpacesModel::Activate(entry, browser()));
  ASSERT_TRUE(registry_->PauseForUser(task));
  ASSERT_TRUE(registry_->ResumeFromUser(task));
  EXPECT_TRUE(space_window->GetWindow()->IsVisible());
  EXPECT_FALSE(browser()->GetWindow()->IsVisible());
  EXPECT_TRUE(workspaces::AgentSpacesModel::CanGoBack(space_window));
  ASSERT_TRUE(workspaces::AgentSpacesModel::GoBack(space_window));
  EXPECT_TRUE(browser()->GetWindow()->IsVisible());

  // Stopping the agent keeps the space up and gives the user's window back.
  ASSERT_TRUE(workspaces::AgentSpacesModel::Activate(entry, browser()));
  ASSERT_TRUE(registry_->StopForUser(task));
  EXPECT_TRUE(browser()->GetWindow()->IsVisible());
  EXPECT_TRUE(space_window->GetWindow()->IsVisible());
}

// The user can make a space of their own, like the "+" space in Ego: a new
// window of the AI browsing profile that takes the place of the current one,
// with no agent in it.
IN_PROC_BROWSER_TEST_F(AgentSpacesOverviewBrowserTest,
                       UserCanMakeASpaceOfTheirOwn) {
  base::test::TestFuture<bool> done;
  workspaces::AgentSpacesModel::CreateUserSpace(browser(), done.GetCallback());
  ASSERT_TRUE(done.Get());

  workspaces::AgentSpacesModel model(base::DoNothing());
  const auto entries = model.GetEntries();
  ASSERT_EQ(entries.size(), 1u);
  EXPECT_EQ(entries[0].space.name, u"Space 1");
  EXPECT_EQ(entries[0].StatusText(),
            l10n_util::GetStringUTF16(IDS_AGENT_SPACE_STATUS_YOURS))
      << "Never 'Stopped': the user made it, nothing was stopped.";
  auto* badge_region = GetHorizontalTabStripRegion(browser());
  workspaces::AgentSpacesBadge* badge = nullptr;
  for (views::View* child :
       badge_region->workspaces_button_for_testing()->children()) {
    if (auto* found = views::AsViewClass<workspaces::AgentSpacesBadge>(child)) {
      badge = found;
    }
  }
  ASSERT_TRUE(badge);
  EXPECT_EQ(badge->GetCountTextForTesting(), u"1")
      << "The number counts every space, the user's own included.";
  EXPECT_EQ(entries[0].space.state,
            ai_chat::ExternalAgentTaskRegistry::SpaceState::kUserOwned)
      << "No agent owns it.";
  ASSERT_FALSE(entries[0].space.tabs.empty());
  BrowserWindowInterface* space_window =
      entries[0].space.tabs[0].Get()->GetBrowserWindowInterface();
  ASSERT_TRUE(space_window);
  EXPECT_TRUE(space_window->GetWindow()->IsVisible());
  EXPECT_FALSE(browser()->GetWindow()->IsVisible());
  EXPECT_EQ(space_window->GetProfile(), profile_);

  // The way back, and a second space numbers on.
  ASSERT_TRUE(workspaces::AgentSpacesModel::GoBack(space_window));
  EXPECT_TRUE(browser()->GetWindow()->IsVisible());
  base::test::TestFuture<bool> second;
  workspaces::AgentSpacesModel::CreateUserSpace(browser(),
                                                second.GetCallback());
  ASSERT_TRUE(second.Get());
  bool found = false;
  for (const auto& entry : model.GetEntries()) {
    found |= entry.space.name == u"Space 2";
  }
  EXPECT_TRUE(found);

  // Closing the first frees its number; the next space does not repeat
  // "Space 2".
  ASSERT_TRUE(workspaces::AgentSpacesModel::Close(entries[0]));
  base::test::TestFuture<bool> third;
  workspaces::AgentSpacesModel::CreateUserSpace(browser(), third.GetCallback());
  ASSERT_TRUE(third.Get());
  std::set<std::u16string> names;
  for (const auto& entry : model.GetEntries()) {
    names.insert(entry.space.name);
  }
  EXPECT_EQ(names, (std::set<std::u16string>{u"Space 1", u"Space 2"}));
}

// Every button of the Spaces menu gets the width its label needs: with three
// side by side the last was cut to "Ov…".
IN_PROC_BROWSER_TEST_F(AgentSpacesOverviewBrowserTest,
                       MenuButtonsAreNotTruncated) {
  ASSERT_FALSE(AddSpace(u"Task").is_null());
  workspaces::AgentSpacesModel model(base::DoNothing());
  ASSERT_TRUE(
      workspaces::AgentSpacesModel::Activate(model.GetEntries()[0], browser()));
  BrowserWindowInterface* space_window =
      tabs_.back().Get()->GetBrowserWindowInterface();

  views::NamedWidgetShownWaiter waiter(views::test::AnyWidgetTestPasskey{},
                                       WorkspacesBubbleView::kWidgetName);
  ClickButton(GetHorizontalTabStripRegion(space_window)
                  ->workspaces_button_for_testing());
  views::Widget* menu = waiter.WaitIfNeededAndGet();
  ASSERT_TRUE(menu);
  menu->LayoutRootViewIfNecessary();
  views::View* contents = menu->widget_delegate()->GetContentsView();

  // Ours only: the workspaces section above has buttons of its own.
  const std::set<std::u16string> ours = {
      l10n_util::GetStringUTF16(IDS_AGENT_BACK_TO_WINDOW),
      l10n_util::GetStringUTF16(IDS_AGENT_NEW_SPACE_BUTTON),
      l10n_util::GetStringUTF16(IDS_AGENT_OVERVIEW_BUTTON),
      l10n_util::GetStringUTF16(IDS_AGENT_SPACE_TAKE_OVER_BUTTON),
      l10n_util::GetStringUTF16(IDS_AGENT_SPACE_STOP_BUTTON)};
  int checked = 0;
  std::function<void(views::View*)> visit = [&](views::View* view) {
    if (auto* button = views::AsViewClass<views::MdTextButton>(view)) {
      if (button->GetVisible() &&
          ours.contains(std::u16string(button->GetText()))) {
        ++checked;
        const gfx::Rect in_menu = views::View::ConvertRectToTarget(
            button->parent(), contents, button->bounds());
        EXPECT_TRUE(contents->GetLocalBounds().Contains(in_menu))
            << button->GetText();
        EXPECT_GE(button->width(), button->GetPreferredSize().width())
            << button->GetText();
      }
    }
    for (views::View* child : view->children()) {
      visit(child);
    }
  };
  visit(contents);
  // Back to my window, New space, Overview, Take over, Stop.
  EXPECT_GE(checked, 5);
  menu->CloseNow();
}

// How a space ended is said in its status: finished, program gone, stopped by
// the user, or simply the user's own.
IN_PROC_BROWSER_TEST_F(AgentSpacesOverviewBrowserTest,
                       StatusSaysHowTheAgentsPartEnded) {
  const auto finished_owner_task = AddSpace(u"Finished one");
  ASSERT_TRUE(registry_->FinishTask(last_owner_, finished_owner_task));
  const auto gone_task = AddSpace(u"Gone one");
  registry_->Disconnect(last_owner_);
  const auto stopped_task = AddSpace(u"Stopped one");
  ASSERT_TRUE(registry_->StopForUser(stopped_task));
  ASSERT_FALSE(registry_->CreateUserSpace(u"Mine").is_null());
  ASSERT_FALSE(finished_owner_task.is_null() || gone_task.is_null());

  std::map<std::u16string, std::u16string> status;
  workspaces::AgentSpacesModel model(base::DoNothing());
  for (const auto& entry : model.GetEntries()) {
    status[entry.space.name] = entry.StatusText();
  }
  EXPECT_EQ(status[u"Finished one"],
            l10n_util::GetStringUTF16(IDS_AGENT_SPACE_STATUS_FINISHED));
  EXPECT_EQ(status[u"Gone one"],
            l10n_util::GetStringUTF16(IDS_AGENT_SPACE_STATUS_DISCONNECTED));
  EXPECT_EQ(status[u"Stopped one"],
            l10n_util::GetStringUTF16(IDS_AGENT_SPACE_STATUS_STOPPED));
  EXPECT_EQ(status[u"Mine"],
            l10n_util::GetStringUTF16(IDS_AGENT_SPACE_STATUS_YOURS));
}

// A space the user made keeps every tab that is in its window, even after the
// tab it started with is closed.
IN_PROC_BROWSER_TEST_F(AgentSpacesOverviewBrowserTest,
                       UserSpaceKeepsItsTabsWhenTheFirstIsClosed) {
  const actor::TaskId task = registry_->CreateUserSpace(u"Mine");
  ASSERT_FALSE(task.is_null());
  BrowserWindowInterface* window = registry_->GetSpaceWindow(task);
  ASSERT_TRUE(window);
  NavigateParams more(window, GURL("about:blank"),
                      ui::PAGE_TRANSITION_AUTO_TOPLEVEL);
  more.disposition = ui::mojom::WindowOpenDisposition::kNewBackgroundTab;
  more.window_action = NavigateParams::WindowAction::kNoAction;
  ::Navigate(&more);
  ASSERT_EQ(window->GetTabStripModel()->count(), 2);
  window->GetTabStripModel()->CloseWebContentsAt(0, TabCloseTypes::CLOSE_NONE);
  ASSERT_EQ(window->GetTabStripModel()->count(), 1);

  const auto spaces = registry_->GetSpaces();
  ASSERT_EQ(spaces.size(), 1u);
  EXPECT_EQ(spaces[0].name, u"Mine");
  EXPECT_EQ(spaces[0].tabs.size(), 1u);
  EXPECT_EQ(registry_->GetSpaceWindow(task), window);
}

// A pinned space is kept by "close all"; an unpinned one is not, and one an
// agent is driving is left alone when only finished spaces are closed.
IN_PROC_BROWSER_TEST_F(AgentSpacesOverviewBrowserTest,
                       CloseUnpinnedSparesPinnedAndRunningSpaces) {
  const actor::TaskId pinned = registry_->CreateUserSpace(u"Pinned");
  const actor::TaskId plain = registry_->CreateUserSpace(u"Plain");
  const actor::TaskId running = AddSpace(u"Running");
  ASSERT_FALSE(pinned.is_null() || plain.is_null() || running.is_null());
  ASSERT_TRUE(registry_->SetPinned(pinned, true));

  EXPECT_EQ(workspaces::AgentSpacesModel::CountUnpinned(/*only_stopped=*/true),
            1u);
  EXPECT_EQ(workspaces::AgentSpacesModel::CountUnpinned(/*only_stopped=*/false),
            2u);
  EXPECT_EQ(workspaces::AgentSpacesModel::CountUnpinnedAgentDriven(), 1u);

  workspaces::AgentSpacesModel::CloseUnpinned(/*only_stopped=*/true);
  std::set<std::u16string> names;
  for (const auto& space : registry_->GetSpaces()) {
    names.insert(space.name);
  }
  EXPECT_EQ(names, (std::set<std::u16string>{u"Pinned", u"Running"}));

  workspaces::AgentSpacesModel::CloseUnpinned(/*only_stopped=*/false);
  names.clear();
  for (const auto& space : registry_->GetSpaces()) {
    names.insert(space.name);
  }
  EXPECT_EQ(names, (std::set<std::u16string>{u"Pinned"}));

  // Closing a pinned space on purpose unpins it.
  ASSERT_TRUE(registry_->CloseSpace(pinned));
  EXPECT_TRUE(
      profile_->GetPrefs()
          ->GetList(ai_chat::ExternalAgentTaskRegistry::kPinnedSpacesPref)
          .empty());
}

// What is pinned is saved with its name and pages, and comes back as the
// user's own space in a window that stays hidden.
IN_PROC_BROWSER_TEST_F(AgentSpacesOverviewBrowserTest,
                       PinnedSpacesAreSavedAndRestored) {
  const actor::TaskId task = registry_->CreateUserSpace(u"Saved");
  ASSERT_FALSE(task.is_null());
  ASSERT_TRUE(registry_->SetPinned(task, true));
  const base::ListValue& saved = profile_->GetPrefs()->GetList(
      ai_chat::ExternalAgentTaskRegistry::kPinnedSpacesPref);
  ASSERT_EQ(saved.size(), 1u);
  EXPECT_EQ(*saved[0].GetDict().FindString("name"), "Saved");
  ASSERT_TRUE(registry_->SetPinned(task, false));
  EXPECT_TRUE(
      profile_->GetPrefs()
          ->GetList(ai_chat::ExternalAgentTaskRegistry::kPinnedSpacesPref)
          .empty());

  // As an earlier run left it.
  base::ListValue pages;
  pages.Append("https://example.com/");
  profile_->GetPrefs()->SetList(
      ai_chat::ExternalAgentTaskRegistry::kPinnedSpacesPref,
      base::ListValue().Append(base::DictValue()
                                   .Set("name", "Back again")
                                   .Set("pages", std::move(pages))));
  registry_->RestorePinnedSpaces();
  const ai_chat::ExternalAgentTaskRegistry::Space* restored = nullptr;
  const auto spaces = registry_->GetSpaces();
  for (const auto& space : spaces) {
    if (space.name == u"Back again") {
      restored = &space;
    }
  }
  ASSERT_TRUE(restored);
  EXPECT_TRUE(restored->pinned);
  EXPECT_EQ(restored->state,
            ai_chat::ExternalAgentTaskRegistry::SpaceState::kUserOwned);
  BrowserWindowInterface* window = registry_->GetSpaceWindow(restored->id);
  ASSERT_TRUE(window);
  EXPECT_FALSE(window->GetWindow()->IsVisible());
  // Restoring twice does not duplicate it.
  registry_->RestorePinnedSpaces();
  EXPECT_EQ(registry_->GetSpaces().size(), spaces.size());
}

// The "+" is the last cell of the overview and makes a space of the user's own.
IN_PROC_BROWSER_TEST_F(AgentSpacesOverviewBrowserTest, PlusCardMakesANewSpace) {
  ASSERT_FALSE(AddSpace(u"Task").is_null());
  agent_browser_->GetWindow()->Show();
  auto* pane = workspaces::AgentSpacesPane::Show(agent_browser_);
  ASSERT_TRUE(pane);
  base::RunLoop().RunUntilIdle();
  pane->DeprecatedLayoutImmediately();
  views::View* plus = pane->GetNewSpaceCardForTesting();
  ASSERT_TRUE(plus);
  EXPECT_TRUE(plus->GetVisible());
  EXPECT_FALSE(plus->bounds().IsEmpty());
  // After the last card, not before it.
  EXPECT_GE(plus->y(), pane->GetCardForTesting(0)->y());
  EXPECT_TRUE(plus->x() > pane->GetCardForTesting(0)->x() ||
              plus->y() > pane->GetCardForTesting(0)->y());

  ClickButton(views::AsViewClass<views::Button>(plus));
  base::RunLoop().RunUntilIdle();
  bool made = false;
  for (const auto& space : registry_->GetSpaces()) {
    made |= space.name == u"Space 1";
  }
  EXPECT_TRUE(made);
}

// The access menu changes AI browsing's settings: whether programs may use it,
// the glow, the dots and the glow colour (never blue).
IN_PROC_BROWSER_TEST_F(AgentSpacesOverviewBrowserTest,
                       AccessMenuChangesTheSettings) {
  workspaces::AgentAccessMenu menu;
  ASSERT_GE(workspaces::AgentSpacesModel::OverlayPresetCount(), 2u);
  // Not toggled here: turning the bridge on would open a real socket and
  // overwrite the running browser's discovery file. The tick follows the pref.
  EXPECT_EQ(
      menu.IsCommandIdChecked(workspaces::AgentAccessMenu::kAllowPrograms),
      workspaces::AgentSpacesModel::BridgeEnabled());

  menu.ExecuteCommand(workspaces::AgentAccessMenu::kGlow, 0);
  EXPECT_FALSE(profile_->GetPrefs()->GetBoolean(
      ai_chat::agent_overlay_prefs::kGlowEnabled));
  menu.ExecuteCommand(workspaces::AgentAccessMenu::kDots, 0);
  EXPECT_FALSE(profile_->GetPrefs()->GetBoolean(
      ai_chat::agent_overlay_prefs::kDotsEnabled));

  menu.ExecuteCommand(workspaces::AgentAccessMenu::kColourBase + 1, 0);
  EXPECT_EQ(workspaces::AgentSpacesModel::OverlayPreset(), 1u);
  EXPECT_TRUE(
      menu.IsCommandIdChecked(workspaces::AgentAccessMenu::kColourBase + 1));
  EXPECT_FALSE(
      menu.IsCommandIdChecked(workspaces::AgentAccessMenu::kColourBase));
  const int green = ai_chat::agent_overlay_prefs::GetColors(
                        profile_->GetPrefs(), /*user_action=*/false)
                        .front();
  EXPECT_GT((green >> 8) & 0xFF, (green >> 16) & 0xFF) << "A green.";
  EXPECT_GT((green >> 8) & 0xFF, green & 0xFF) << "Not a blue.";
  menu.ExecuteCommand(workspaces::AgentAccessMenu::kColourBase, 0);
  EXPECT_EQ(workspaces::AgentSpacesModel::OverlayPreset(), 0u);
}

// The close button appears when the pointer is on the card and must stay while
// the pointer is on the button itself, not vanish as it is reached.
IN_PROC_BROWSER_TEST_F(AgentSpacesOverviewBrowserTest,
                       CardKeepsItsCloseButtonWhilePointerIsOnIt) {
  ASSERT_FALSE(AddSpace(u"Task").is_null());
  agent_browser_->GetWindow()->Show();
  auto* pane = workspaces::AgentSpacesPane::Show(agent_browser_);
  ASSERT_TRUE(pane);
  base::RunLoop().RunUntilIdle();
  pane->DeprecatedLayoutImmediately();
  auto* card = pane->GetCardForTesting(0);
  views::View* close = card->GetCloseButtonForTesting();
  ASSERT_FALSE(close->GetVisible()) << "Nothing hovers the card yet.";

  auto* root =
      static_cast<views::internal::RootView*>(card->GetWidget()->GetRootView());
  const auto move_to = [&](views::View* target) {
    gfx::Point point = target->GetLocalBounds().CenterPoint();
    views::View::ConvertPointToWidget(target, &point);
    root->OnMouseMoved(ui::MouseEvent(ui::EventType::kMouseMoved, point, point,
                                      ui::EventTimeForNow(), 0, 0));
  };
  move_to(card);
  EXPECT_TRUE(close->GetVisible()) << "The pointer is on the card.";
  move_to(close);
  EXPECT_TRUE(close->GetVisible()) << "The pointer is on the button.";
}

// The overview's close button must be inside the pane at every window width,
// however many header buttons that leaves no room for.
IN_PROC_BROWSER_TEST_F(AgentSpacesOverviewBrowserTest,
                       OverviewCloseButtonStaysInViewAtAnyWidth) {
  ASSERT_FALSE(AddSpace(u"Task").is_null());
  agent_browser_->GetWindow()->Show();
  auto* pane = workspaces::AgentSpacesPane::Show(agent_browser_);
  ASSERT_TRUE(pane);
  for (const int width : {1500, 1180, 900, 700, 520}) {
    SCOPED_TRACE(width);
    agent_browser_->GetWindow()->SetBounds(gfx::Rect(0, 0, width, 800));
    base::RunLoop().RunUntilIdle();
    pane->DeprecatedLayoutImmediately();
    views::View* close = pane->GetCloseButtonForTesting();
    ASSERT_TRUE(close->GetVisible());
    const gfx::Rect in_pane = views::View::ConvertRectToTarget(
        close->parent(), pane, close->bounds());
    EXPECT_TRUE(pane->GetLocalBounds().Contains(in_pane))
        << "pane " << pane->GetLocalBounds().ToString() << " close "
        << in_pane.ToString();
  }
}

// Brave restores the last session by default; an AI browsing profile must not,
// or its first window brings back every space window of earlier runs.
IN_PROC_BROWSER_TEST_F(AgentSpacesOverviewBrowserTest,
                       AgentProfileNeverRestoresALastSession) {
  EXPECT_EQ(profile_->GetPrefs()->GetInteger(::prefs::kRestoreOnStartup),
            SessionStartupPref::kPrefValueNewTab);
}

// Closing a space ends it, closes its window and gives the user's window back.
IN_PROC_BROWSER_TEST_F(AgentSpacesOverviewBrowserTest,
                       ClosingASpaceEndsItAndRestoresTheUsersWindow) {
  ASSERT_FALSE(AddSpace(u"Research").is_null());
  const tabs::TabHandle tab = tabs_.back();
  workspaces::AgentSpacesModel model(base::DoNothing());
  const auto entry = model.GetEntries()[0];
  ASSERT_TRUE(workspaces::AgentSpacesModel::Activate(entry, browser()));
  ASSERT_FALSE(browser()->GetWindow()->IsVisible());

  ASSERT_TRUE(workspaces::AgentSpacesModel::Close(entry));
  EXPECT_TRUE(browser()->GetWindow()->IsVisible());
  EXPECT_TRUE(registry_->GetSpaces().empty());
  EXPECT_TRUE(base::test::RunUntil([&] { return !tab.Get(); }))
      << "The space's window goes with it.";
  EXPECT_FALSE(workspaces::AgentSpacesModel::Close(entry))
      << "A space closes once.";
}

// A space the user owns closes the same way, with no agent to stop.
IN_PROC_BROWSER_TEST_F(AgentSpacesOverviewBrowserTest,
                       UserSpaceClosesAndRenames) {
  base::test::TestFuture<bool> done;
  workspaces::AgentSpacesModel::CreateUserSpace(browser(), done.GetCallback());
  ASSERT_TRUE(done.Get());
  workspaces::AgentSpacesModel model(base::DoNothing());
  const auto entry = model.GetEntries()[0];

  EXPECT_FALSE(workspaces::AgentSpacesModel::Rename(entry, u"   "));
  ASSERT_TRUE(workspaces::AgentSpacesModel::Rename(entry, u"  Banking  "));
  EXPECT_EQ(model.GetEntries()[0].space.name, u"Banking");

  // Nothing is running in it, so closing asks nothing.
  workspaces::CloseAgentSpaceAskingFirst(entry, browser());
  EXPECT_TRUE(base::test::RunUntil([&] { return model.GetEntries().empty(); }));
  EXPECT_TRUE(browser()->GetWindow()->IsVisible());
}

// When the agent finishes, its space stays up for the user; it does not turn
// into a window nobody can reach.
IN_PROC_BROWSER_TEST_F(AgentSpacesOverviewBrowserTest,
                       FinishedSpaceStaysForTheUser) {
  const actor::TaskId task = AddSpace(u"Report");
  ASSERT_FALSE(task.is_null());
  const tabs::TabHandle tab = tabs_.back();
  ASSERT_TRUE(registry_->FinishTask(last_owner_, task));

  const auto spaces = registry_->GetSpaces();
  ASSERT_EQ(spaces.size(), 1u);
  EXPECT_EQ(spaces[0].state,
            ai_chat::ExternalAgentTaskRegistry::SpaceState::kUserOwned);
  EXPECT_TRUE(tab.Get());
  EXPECT_FALSE(registry_->PauseForUser(task))
      << "The agent is out of it; nothing to take over.";
  base::test::TestFuture<tabs::TabHandle> future;
  registry_->CreateTab(last_owner_, task, future.GetCallback());
  EXPECT_FALSE(future.Take().Get()) << "The finished program can't add tabs.";
}

// Design-review harness, disabled by default: writes screenshots of the agent
// UI (Spaces menu, overview wide/narrow/hover) to /tmp/ui-shots. Run with
// --gtest_also_run_disabled_tests on a machine with the screen on.
IN_PROC_BROWSER_TEST_F(AgentSpacesOverviewBrowserTest,
                       DISABLED_CaptureScreens) {
  base::ScopedAllowBlockingForTesting allow_blocking;
  const base::FilePath dir(FILE_PATH_LITERAL("/tmp/ui-shots"));
  ASSERT_TRUE(base::CreateDirectory(dir));
  auto settle = [] {
    base::RunLoop loop;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE, loop.QuitClosure(), base::Milliseconds(900));
    loop.Run();
  };
  auto capture = [&](views::Widget* widget, const std::string& name) {
    widget->LayoutRootViewIfNecessary();
    settle();
    base::test::TestFuture<scoped_refptr<base::RefCountedMemory>> png;
    ui::GrabWindowSnapshotAsPNG(
        widget->GetNativeWindow(),
        gfx::Rect(widget->GetWindowBoundsInScreen().size()), png.GetCallback());
    auto data = png.Take();
    ASSERT_TRUE(data);
    ASSERT_TRUE(base::WriteFile(dir.AppendASCII(name + ".png"), *data));
  };
  auto page = [](const char* background, const char* title) {
    return GURL(std::string("data:text/html,<body style=\"margin:0;padding:"
                            "40px;font:700 34px system-ui;color:white;"
                            "background:") +
                background + "\">" + title + "</body>");
  };

  const actor::TaskId a = AddSpace(u"API research", u"claude-code");
  const auto owner_a = last_owner_;
  const actor::TaskId b = AddSpace(u"Invoice export", u"brave-ai-cli");
  const auto owner_b = last_owner_;
  const actor::TaskId c = AddSpace(u"Flight booking", u"claude-code");
  const actor::TaskId e = AddSpace(u"Weekly report", u"claude-code");
  const auto owner_e = last_owner_;
  const actor::TaskId f = AddSpace(u"Code review", u"codex");
  const auto owner_f = last_owner_;
  ASSERT_EQ(tabs_.size(), 5u);
  // With BRAVE_AI_SHOT_PAGES pointing at a directory of docs/login/flights/
  // report/review .html pages (tools/brave-ai-build/readme-pages), the spaces
  // show realistic pages; otherwise flat coloured placeholders.
  const std::string pages_dir =
      base::Environment::Create()->GetVar("BRAVE_AI_SHOT_PAGES").value_or("");
  const std::array<const char*, 5> names = {"docs", "login", "flights",
                                            "report", "review"};
  const std::array<const char*, 5> backgrounds = {
      "%23123b6d", "%23242424", "%23215f4a", "%23653a1e", "%23401f5c"};
  for (size_t i = 0; i < tabs_.size(); ++i) {
    const GURL url =
        pages_dir.empty()
            ? page(backgrounds[i], names[i])
            : net::FilePathToFileURL(
                  base::FilePath::FromUTF8Unsafe(pages_dir).AppendASCII(
                      std::string(names[i]) + ".html"));
    ASSERT_TRUE(content::NavigateToURL(tabs_[i].Get()->GetContents(), url));
  }
  ASSERT_TRUE(registry_->SetActionSummary(
      owner_a, a, u"Reading the webhook docs and noting retry rules"));
  ASSERT_TRUE(registry_->SetActionSummary(owner_f, f,
                                          u"Reviewing PR #284 on sync-engine"));
  ASSERT_TRUE(registry_->RequestHandover(
      owner_b, b, u"Log in to Ledgerly, then press Return"));
  ASSERT_TRUE(registry_->PauseForUser(c));
  ASSERT_TRUE(registry_->FinishTask(owner_e, e));
  const actor::TaskId d = registry_->CreateUserSpace(u"Space 1");
  ASSERT_FALSE(d.is_null());
  registry_->GetSpaceWindow(d)->GetWindow()->Hide();
  browser()->GetWindow()->Show();

  // The Spaces menu from the user's own window.
  {
    views::NamedWidgetShownWaiter waiter(views::test::AnyWidgetTestPasskey{},
                                         WorkspacesBubbleView::kWidgetName);
    ClickButton(GetHorizontalTabStripRegion(browser())
                    ->workspaces_button_for_testing());
    views::Widget* menu = waiter.WaitIfNeededAndGet();
    ASSERT_TRUE(menu);
    capture(BrowserView::GetBrowserViewForBrowser(browser())->GetWidget(),
            "user-window-with-menu");
    capture(menu, "spaces-menu");
    menu->CloseNow();
  }

  // The overview, wide and narrow, and a hovered card.
  views::Widget* agent_widget =
      BrowserView::GetBrowserViewForBrowser(agent_browser_)->GetWidget();
  agent_browser_->GetWindow()->Show();
  agent_browser_->GetWindow()->SetBounds(gfx::Rect(40, 40, 1280, 820));
  auto* pane = workspaces::AgentSpacesPane::Show(agent_browser_);
  ASSERT_TRUE(pane);
  capture(agent_widget, "overview-wide");
  pane->GetCardForTesting(0)->SetHoveredForTesting(true);
  capture(agent_widget, "overview-hover-running");
  pane->GetCardForTesting(0)->SetHoveredForTesting(false);
  pane->GetCardForTesting(3)->SetHoveredForTesting(true);
  capture(agent_widget, "overview-hover-stopped");
  pane->GetCardForTesting(3)->SetHoveredForTesting(false);
  // No side panel, as in a normal window: the pane must not run under the
  // sidebar strip.
  SidePanelUI::From(agent_browser_)->Close();
  capture(agent_widget, "overview-no-sidepanel");
  agent_browser_->GetWindow()->SetBounds(gfx::Rect(40, 40, 720, 760));
  capture(agent_widget, "overview-narrow");

  // The on-page overlay: the agent working, and the agent waiting for the user.
  workspaces::AgentSpacesModel model(base::DoNothing());
  const std::vector<std::pair<actor::TaskId, std::string>> spaces = {
      {a, "space-agent-control"}, {b, "space-needs-you"}};
  for (const auto& [id, name] : spaces) {
    for (const auto& entry : model.GetEntries()) {
      if (entry.space.id != id) {
        continue;
      }
      ASSERT_TRUE(workspaces::AgentSpacesModel::Activate(entry, browser()));
      BrowserWindowInterface* window = registry_->GetSpaceWindow(id);
      ASSERT_TRUE(window);
      views::Widget* space_widget =
          BrowserView::GetBrowserViewForBrowser(window)->GetWidget();
      capture(space_widget, name);
      if (id == b) {
        // The user presses Return: the agent is back in control, and the
        // overlay's glow and dots must come back with it.
        ASSERT_TRUE(registry_->ResumeFromUser(id));
        capture(space_widget, "space-after-return");
      }
      ASSERT_TRUE(workspaces::AgentSpacesModel::GoBack(window));
    }
  }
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
  // The test owns the widget, so a close is a request to it.
  bool close_requested = false;
  auto bubble_widget = views::BubbleDialogDelegate::CreateBubble(
      bubble.get(),
      base::BindLambdaForTesting(
          [&](views::Widget::ClosedReason) { close_requested = true; }));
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
  // The menu steps aside once the pane has taken over.
  EXPECT_TRUE(base::test::RunUntil([&] { return close_requested; }));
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
