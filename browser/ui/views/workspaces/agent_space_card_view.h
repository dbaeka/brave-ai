/* Copyright (c) 2026 The Brave Authors. All rights reserved.
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this file,
 * You can obtain one at https://mozilla.org/MPL/2.0/. */

#ifndef BRAVE_BROWSER_UI_VIEWS_WORKSPACES_AGENT_SPACE_CARD_VIEW_H_
#define BRAVE_BROWSER_UI_VIEWS_WORKSPACES_AGENT_SPACE_CARD_VIEW_H_

#include "brave/components/ai_chat/core/common/buildflags/buildflags.h"

#if BUILDFLAG(ENABLE_BRAVE_AI_CHAT_AGENT_PROFILE)
#include <memory>
#include <string>

#include "base/files/file_path.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/timer/timer.h"
#include "brave/browser/ui/views/workspaces/agent_space_context_menu.h"
#include "brave/browser/ui/views/workspaces/agent_space_preview.h"
#include "brave/browser/ui/views/workspaces/agent_spaces_model.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/mojom/menu_source_type.mojom-forward.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/views/context_menu_controller.h"
#include "ui/views/view.h"

class BrowserWindowInterface;

namespace ui {
class MouseEvent;
}

namespace views {
class ImageView;
class Label;
}  // namespace views

namespace workspaces {

class AgentSpaceThumbnail;

// One agent space in the overview: a live preview of its page, its name, who
// controls it and in which profile. Clicking the card opens the space; on
// hover or keyboard focus Take over / Return and Stop appear over the preview.
class AgentSpaceCardView : public views::View,
                           public views::ContextMenuController {
  METADATA_HEADER(AgentSpaceCardView, views::View)

 public:
  using Entry = AgentSpacesModel::Entry;
  using ActivateCallback = base::RepeatingCallback<void(const Entry&)>;

  // `on_activate` runs when the card is clicked; `on_opened` after the context
  // menu opened the space. `from` is the window the card is shown in.
  AgentSpaceCardView(Entry entry,
                     BrowserWindowInterface* from,
                     ActivateCallback on_activate,
                     base::RepeatingClosure on_opened);
  AgentSpaceCardView(const AgentSpaceCardView&) = delete;
  AgentSpaceCardView& operator=(const AgentSpaceCardView&) = delete;
  ~AgentSpaceCardView() override;

  // Applies a newer snapshot of the same space without rebuilding the card, so
  // the preview keeps its image instead of flashing.
  void Update(Entry entry);

  const base::FilePath& profile_path() const { return entry_.profile_path; }
  int task_id() const { return entry_.space.id.value(); }

  // Height the card needs when laid out `width` wide.
  int CalculateHeightForWidth(int width) const;

  std::u16string GetSubtitleForTesting() const;
  views::View* GetControlsForTesting() const;
  views::View* GetCloseButtonForTesting() const;
  void SetHoveredForTesting(bool hovered) { SetHovered(hovered); }
  bool HasPreviewForTesting() const { return preview_ != nullptr; }
  bool HasPreviewImageForTesting() const { return !preview_image_.isNull(); }

  // views::View:
  gfx::Size CalculatePreferredSize(
      const views::SizeBounds& available_size) const override;
  void Layout(PassKey) override;
  bool OnMousePressed(const ui::MouseEvent& event) override;
  void OnMouseEntered(const ui::MouseEvent& event) override;
  void OnMouseExited(const ui::MouseEvent& event) override;
  bool OnKeyPressed(const ui::KeyEvent& event) override;
  ui::Cursor GetCursor(const ui::MouseEvent& event) override;
  void OnFocus() override;
  void OnBlur() override;
  void AddedToWidget() override;
  void RemovedFromWidget() override;
  bool GetNeedsNotificationWhenVisibleBoundsChange() const override;
  void OnVisibleBoundsChanged() override;

  // views::ContextMenuController:
  void ShowContextMenuForViewImpl(
      views::View* source,
      const gfx::Point& point,
      ui::mojom::MenuSourceType source_type) override;

  // The menu the context menu would show, for tests.
  std::unique_ptr<AgentSpaceContextMenu> CreateContextMenuForTesting() const;

 private:
  void Rebuild();
  void RefreshText();
  void SetHovered(bool hovered);
  void UpdateControlsVisibility();
  void StartPreview();
  // Starts, keeps or stops the live preview depending on whether the card is
  // scrolled into view.
  void UpdatePreview(bool restart);
  void OnPreviewImage(const gfx::ImageSkia& image);
  void OnControl();
  void OnStop();
  void OnClose();
  void ClearRefusal();

  Entry entry_;
  raw_ptr<BrowserWindowInterface> from_;
  ActivateCallback on_activate_;
  base::RepeatingClosure on_opened_;
  std::unique_ptr<AgentSpaceContextMenu> context_menu_;
  bool hovered_ = false;
  bool refused_ = false;
  raw_ptr<AgentSpaceThumbnail> thumbnail_ = nullptr;
  raw_ptr<views::View> title_row_ = nullptr;
  raw_ptr<views::View> status_dot_ = nullptr;
  raw_ptr<views::Label> name_label_ = nullptr;
  raw_ptr<views::ImageView> pin_icon_ = nullptr;
  raw_ptr<views::Label> subtitle_label_ = nullptr;
  gfx::ImageSkia preview_image_;
  std::unique_ptr<AgentSpacePreview> preview_;
  base::OneShotTimer refusal_timer_;
  base::WeakPtrFactory<AgentSpaceCardView> weak_factory_{this};
};

}  // namespace workspaces
#endif  // BUILDFLAG(ENABLE_BRAVE_AI_CHAT_AGENT_PROFILE)

#endif  // BRAVE_BROWSER_UI_VIEWS_WORKSPACES_AGENT_SPACE_CARD_VIEW_H_
