/* Copyright (c) 2026 The Brave Authors. All rights reserved.
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this file,
 * You can obtain one at https://mozilla.org/MPL/2.0/. */

#ifndef BRAVE_BROWSER_UI_VIEWS_WORKSPACES_AGENT_SPACE_INDICATOR_H_
#define BRAVE_BROWSER_UI_VIEWS_WORKSPACES_AGENT_SPACE_INDICATOR_H_

#include "brave/components/ai_chat/core/common/buildflags/buildflags.h"

#if BUILDFLAG(ENABLE_BRAVE_AI_CHAT_AGENT_PROFILE)
#include <memory>
#include <string>

#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "brave/browser/ui/views/workspaces/agent_spaces_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model_observer.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/views/controls/button/button.h"

class BrowserWindowInterface;
class TabStripModel;

namespace views {
class Label;
}

namespace workspaces {

// Always-visible label in the toolbar of an AI browsing window: which profile
// this window belongs to and, while the current tab belongs to an agent space,
// which space. Clicking it opens the overview of all spaces.
class AgentSpaceIndicator : public views::Button, public TabStripModelObserver {
  METADATA_HEADER(AgentSpaceIndicator, views::Button)

 public:
  explicit AgentSpaceIndicator(BrowserWindowInterface* browser);
  AgentSpaceIndicator(const AgentSpaceIndicator&) = delete;
  AgentSpaceIndicator& operator=(const AgentSpaceIndicator&) = delete;
  ~AgentSpaceIndicator() override;

  // The space name shown, or the profile's name when the tab is in no space.
  std::u16string GetTitleForTesting() const;
  // The profile name shown beside a space name; empty when there is none.
  std::u16string GetProfileForTesting() const;

  // TabStripModelObserver:
  void OnTabStripModelChanged(
      TabStripModel* tab_strip_model,
      const TabStripModelChange& change,
      const TabStripSelectionChange& selection) override;

 private:
  void Refresh();
  void OnPressed();

  raw_ptr<BrowserWindowInterface> browser_;
  std::unique_ptr<AgentSpacesModel> model_;
  raw_ptr<views::View> dot_ = nullptr;
  raw_ptr<views::Label> title_ = nullptr;
  raw_ptr<views::Label> profile_ = nullptr;
  base::WeakPtrFactory<AgentSpaceIndicator> weak_factory_{this};
};

// The indicator for an AI browsing window; null for any other window.
std::unique_ptr<views::View> CreateAgentSpaceIndicatorIfNeeded(
    BrowserWindowInterface* browser);

}  // namespace workspaces
#endif  // BUILDFLAG(ENABLE_BRAVE_AI_CHAT_AGENT_PROFILE)

#endif  // BRAVE_BROWSER_UI_VIEWS_WORKSPACES_AGENT_SPACE_INDICATOR_H_
