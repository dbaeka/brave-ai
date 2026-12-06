// Copyright (c) 2026 The Brave Authors. All rights reserved.
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this file,
// You can obtain one at https://mozilla.org/MPL/2.0/.

#ifndef BRAVE_BROWSER_UI_VIEWS_WORKSPACES_AGENT_SPACES_BADGE_H_
#define BRAVE_BROWSER_UI_VIEWS_WORKSPACES_AGENT_SPACES_BADGE_H_

#include "brave/components/ai_chat/core/common/buildflags/buildflags.h"

#if BUILDFLAG(ENABLE_BRAVE_AI_CHAT_AGENT_PROFILE)

#include <memory>
#include <string>

#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "brave/browser/ui/views/workspaces/agent_spaces_model.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/views/view.h"
#include "ui/views/view_observer.h"

namespace gfx {
class Canvas;
}

namespace views {
class Button;
}

namespace workspaces {

// Turns the Spaces button into a numbered circle while AI spaces exist: the
// number of running spaces in any AI browsing profile inside a ring in the
// agent colour, and the warning colour while one of them waits for the user.
// It covers the button's icon and lets every click through to the button, so
// the button works as before; with no spaces it is invisible and the button
// is just the Spaces button.
class AgentSpacesBadge : public views::View, public views::ViewObserver {
  METADATA_HEADER(AgentSpacesBadge, views::View)

 public:
  // Adds the badge to `button`, which owns it.
  static AgentSpacesBadge* AttachTo(views::Button* button);

  explicit AgentSpacesBadge(views::Button* button);
  AgentSpacesBadge(const AgentSpacesBadge&) = delete;
  AgentSpacesBadge& operator=(const AgentSpacesBadge&) = delete;
  ~AgentSpacesBadge() override;

  // The number shown; empty while there are no spaces.
  std::u16string GetCountTextForTesting() const { return count_text_; }
  bool NeedsAttentionForTesting() const { return attention_; }

  // views::View:
  bool GetCanProcessEventsWithinSubtree() const override;
  void OnPaint(gfx::Canvas* canvas) override;

  // views::ViewObserver:
  void OnViewBoundsChanged(views::View* observed_view) override;

 private:
  void Refresh();
  void Position();

  raw_ptr<views::Button> button_;
  std::unique_ptr<AgentSpacesModel> model_;
  std::u16string count_text_;
  bool attention_ = false;
  ui::ColorVariant ring_color_;
  base::ScopedObservation<views::View, views::ViewObserver> observation_{this};
  base::WeakPtrFactory<AgentSpacesBadge> weak_factory_{this};
};

}  // namespace workspaces

#endif  // BUILDFLAG(ENABLE_BRAVE_AI_CHAT_AGENT_PROFILE)

#endif  // BRAVE_BROWSER_UI_VIEWS_WORKSPACES_AGENT_SPACES_BADGE_H_
