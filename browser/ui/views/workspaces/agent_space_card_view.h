/* Copyright (c) 2026 The Brave Authors. All rights reserved.
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this file,
 * You can obtain one at https://mozilla.org/MPL/2.0/. */

#ifndef BRAVE_BROWSER_UI_VIEWS_WORKSPACES_AGENT_SPACE_CARD_VIEW_H_
#define BRAVE_BROWSER_UI_VIEWS_WORKSPACES_AGENT_SPACE_CARD_VIEW_H_

#include "brave/components/ai_chat/core/common/buildflags/buildflags.h"

#if BUILDFLAG(ENABLE_BRAVE_AI_CHAT_AGENT_PROFILE)
#include <memory>

#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "brave/browser/ai_chat/external_agent_task_registry.h"
#include "chrome/browser/ui/thumbnails/thumbnail_image.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/views/view.h"

namespace ui {
class MouseEvent;
}

namespace views {
class ImageView;
}

class Profile;

namespace views {
class Widget;
}

namespace workspaces {

void ActivateAgentSpace(Profile* profile, int task_id, views::Widget* widget);

class AgentSpaceCardView : public views::View {
  METADATA_HEADER(AgentSpaceCardView, views::View)

 public:
  AgentSpaceCardView(Profile* profile,
                     ai_chat::ExternalAgentTaskRegistry::Space space);
  AgentSpaceCardView(const AgentSpaceCardView&) = delete;
  AgentSpaceCardView& operator=(const AgentSpaceCardView&) = delete;
  ~AgentSpaceCardView() override;

  int task_id() const { return task_id_; }

  // Height the card needs when laid out `width` wide: a 16:9 thumbnail plus
  // the status row and optional action line.
  int CalculateHeightForWidth(int width) const;

  // views::View:
  gfx::Size CalculatePreferredSize(
      const views::SizeBounds& available_size) const override;
  void Layout(PassKey) override;

 private:
  void OnControl();
  void OnStop();
  bool OnMousePressed(const ui::MouseEvent& event) override;
  void OnMouseEntered(const ui::MouseEvent& event) override;
  void OnMouseExited(const ui::MouseEvent& event) override;

  raw_ptr<Profile> profile_;
  const int task_id_;
  ai_chat::ExternalAgentTaskRegistry::SpaceState state_;
  raw_ptr<views::ImageView> thumbnail_view_ = nullptr;
  raw_ptr<views::View> actions_ = nullptr;
  std::unique_ptr<ThumbnailImage::Subscription> thumbnail_subscription_;
  base::WeakPtrFactory<AgentSpaceCardView> weak_factory_{this};
};

}  // namespace workspaces
#endif

#endif  // BRAVE_BROWSER_UI_VIEWS_WORKSPACES_AGENT_SPACE_CARD_VIEW_H_
