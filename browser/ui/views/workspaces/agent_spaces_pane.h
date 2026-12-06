/* Copyright (c) 2026 The Brave Authors. All rights reserved.
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this file,
 * You can obtain one at https://mozilla.org/MPL/2.0/. */

#ifndef BRAVE_BROWSER_UI_VIEWS_WORKSPACES_AGENT_SPACES_PANE_H_
#define BRAVE_BROWSER_UI_VIEWS_WORKSPACES_AGENT_SPACES_PANE_H_

#include "brave/components/ai_chat/core/common/buildflags/buildflags.h"

#if BUILDFLAG(ENABLE_BRAVE_AI_CHAT_AGENT_PROFILE)
#include <memory>

#include "base/files/file_path.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "brave/browser/ui/views/workspaces/agent_spaces_model.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/views/view.h"
#include "ui/views/view_observer.h"

class BrowserWindowInterface;

namespace views {
class FlexLayoutView;
class Label;
class ScrollView;
}  // namespace views

namespace workspaces {

class AgentAccessMenu;
class AgentNewSpaceMenu;
class AgentSpaceCardView;
class AgentSpacesContent;

// The agent spaces overview: a pane that fills the browser's content area,
// like a page of its own, instead of a window floating above it. It lists
// every agent space as a card with a live preview, grouped by profile when
// more than one profile has spaces. One pane per browser window.
class AgentSpacesPane : public views::View, public views::ViewObserver {
  METADATA_HEADER(AgentSpacesPane, views::View)

 public:
  ~AgentSpacesPane() override;

  // Opens the pane over the window's content area, or returns the one that is
  // already open. Null when the window has no browser view.
  static AgentSpacesPane* Show(BrowserWindowInterface* browser);
  // The open pane of this window, or null.
  static AgentSpacesPane* Get(BrowserWindowInterface* browser);

  // Closes the pane. Safe to call from inside one of its own callbacks.
  void Close();

  // The number of card columns used for a pane `width` wide: 1 to 4.
  static int ColumnsForWidth(int width);

  size_t CardCountForTesting() const;
  AgentSpaceCardView* GetCardForTesting(size_t index) const;
  int ColumnCountForTesting() const { return columns_; }
  views::View* GetEmptyStateForTesting() const { return empty_state_; }
  views::View* GetCloseButtonForTesting() const;
  // The "+" cell at the end of the grid; null when there are no spaces.
  views::View* GetNewSpaceCardForTesting() const;
  views::View* GetBackButtonForTesting() const { return back_button_; }
  views::View* GetNewSpaceButtonForTesting() const { return new_space_button_; }
  bool IsClosingForTesting() const { return closing_; }

  // views::View:
  void Layout(PassKey) override;
  bool OnKeyPressed(const ui::KeyEvent& event) override;
  bool OnMousePressed(const ui::MouseEvent& event) override;
  void AddedToWidget() override;

  // views::ViewObserver:
  void OnViewBoundsChanged(views::View* observed_view) override;
  void OnViewIsDeleting(views::View* observed_view) override;

 private:
  explicit AgentSpacesPane(BrowserWindowInterface* browser);

  void Build();
  void Unregister();
  void Refresh();
  void OnActivate(const AgentSpacesModel::Entry& entry);
  void ShowAccessMenu();
  void OnBack();
  void OnNewSpace();
  // Makes a space of the user's own; with several AI browsing profiles, asks
  // which one first, in a menu under `anchor`.
  void StartNewSpace(views::View* anchor);
  void OnNewSpaceDone(bool created);
  void FitToContentArea();
  void UpdateHeader(const std::vector<AgentSpacesModel::Entry>& entries);

  raw_ptr<BrowserWindowInterface> browser_;
  raw_ptr<views::View> browser_view_ = nullptr;
  raw_ptr<views::View> contents_container_ = nullptr;
  raw_ptr<views::FlexLayoutView> header_ = nullptr;
  raw_ptr<views::Label> note_ = nullptr;
  raw_ptr<views::Label> count_chip_ = nullptr;
  raw_ptr<views::Label> running_chip_ = nullptr;
  raw_ptr<views::View> back_button_ = nullptr;
  raw_ptr<views::View> new_space_button_ = nullptr;
  raw_ptr<views::View> access_button_ = nullptr;
  std::unique_ptr<AgentAccessMenu> access_menu_;
  std::unique_ptr<AgentNewSpaceMenu> new_space_menu_;
  raw_ptr<views::View> close_button_ = nullptr;
  raw_ptr<views::ScrollView> scroll_ = nullptr;
  raw_ptr<AgentSpacesContent> content_ = nullptr;
  raw_ptr<views::View> empty_state_ = nullptr;
  int columns_ = 1;
  bool closing_ = false;
  std::unique_ptr<AgentSpacesModel> model_;
  base::ScopedObservation<views::View, views::ViewObserver>
      container_observation_{this};
  base::ScopedObservation<views::View, views::ViewObserver>
      browser_view_observation_{this};
  base::WeakPtrFactory<AgentSpacesPane> weak_factory_{this};
};

}  // namespace workspaces
#endif  // BUILDFLAG(ENABLE_BRAVE_AI_CHAT_AGENT_PROFILE)

#endif  // BRAVE_BROWSER_UI_VIEWS_WORKSPACES_AGENT_SPACES_PANE_H_
