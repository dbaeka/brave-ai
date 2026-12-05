/* Copyright (c) 2026 The Brave Authors. All rights reserved.
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this file,
 * You can obtain one at https://mozilla.org/MPL/2.0/. */

#ifndef BRAVE_BROWSER_UI_VIEWS_AGENT_OVERLAY_AGENT_OVERLAY_VIEW_H_
#define BRAVE_BROWSER_UI_VIEWS_AGENT_OVERLAY_AGENT_OVERLAY_VIEW_H_

#include <array>
#include <memory>
#include <string>
#include <vector>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/vector2d.h"
#include "ui/views/animation/animation_abort_handle.h"
#include "ui/views/view.h"
#include "ui/views/view_targeter_delegate.h"

namespace views {
class Label;
class MdTextButton;
}  // namespace views

class AgentOverlayEffectsView;
class AgentOverlayDotView;
class AgentOverlayGripView;

// Full-window overlay shown while an agent works in a window: a soft edge glow
// and an edge-faded dot grid that never intercept input, plus a floating
// control pill (grip, activity dots, task name, status, Take over / Stop).
// Colours are 0xRRGGBB values from the profile's overlay prefs.
class AgentOverlayView : public views::View,
                         public views::ViewTargeterDelegate {
  METADATA_HEADER(AgentOverlayView, views::View)

 public:
  AgentOverlayView(std::vector<int> colors,
                   bool glow_enabled,
                   bool dots_enabled,
                   base::RepeatingClosure take_over,
                   base::RepeatingClosure return_to_agent,
                   base::RepeatingClosure stop);
  ~AgentOverlayView() override;

  void SetSpace(std::u16string name,
                std::u16string status,
                std::u16string action_summary,
                bool user_action);
  void SetColors(std::vector<int> colors);
  void SetStatus(std::u16string status);
  void SetEffects(bool glow_enabled, bool dots_enabled);
  // Pulses the glow and activity dots while the agent is in control; static
  // otherwise or when the user prefers reduced motion.
  void SetAnimating(bool agent_control);
  // Returns the pill to its default bottom-centre position.
  void ResetPosition();

  gfx::Rect GetPillBoundsForTesting() const { return pill_bounds_; }
  views::View* GetGripForTesting() const;
  std::u16string GetStatusForTesting() const;
  int GetAccentForTesting() const { return colors_.front(); }
  // Whether the glow, dot grid and activity dots are on screen. They only are
  // while the agent is in control.
  bool AreEffectsShownForTesting() const;

  // views::View:
  void Layout(PassKey) override;
  void OnBoundsChanged(const gfx::Rect& previous_bounds) override;
  void VisibilityChanged(views::View* starting_from, bool is_visible) override;

  // views::ViewTargeterDelegate: only the pill takes input, so the glow and
  // dot grid leave the page below interactive.
  bool DoesIntersectRect(const views::View* target,
                         const gfx::Rect& rect) const override;

 private:
  void ApplyColors();
  void MovePillBy(const gfx::Vector2d& delta);
  void StartEffectsAnimation();
  void StopEffectsAnimation();
  void StartDotsAnimation();
  void StopDotsAnimation();
  void PlayEntrance();
  // Shows the glow, dot grid and activity dots while the agent works and hides
  // them (with a short fade) while the user has control.
  void SetAgentEffectsShown(bool shown);

  std::vector<int> colors_;
  bool effects_shown_ = true;
  bool glow_enabled_;
  bool dots_enabled_;
  bool user_action_ = false;
  gfx::Rect pill_bounds_;
  // Offset of the pill from its default position, set by dragging the grip.
  gfx::Vector2d drag_offset_;
  raw_ptr<AgentOverlayEffectsView> effects_view_ = nullptr;
  raw_ptr<views::View> pill_ = nullptr;
  raw_ptr<AgentOverlayGripView> grip_view_ = nullptr;
  raw_ptr<views::View> activity_view_ = nullptr;
  std::array<raw_ptr<AgentOverlayDotView>, 3> activity_dots_ = {};
  raw_ptr<views::Label> name_label_ = nullptr;
  raw_ptr<views::Label> action_label_ = nullptr;
  raw_ptr<views::Label> status_label_ = nullptr;
  raw_ptr<views::MdTextButton> takeover_button_ = nullptr;
  raw_ptr<views::MdTextButton> stop_button_ = nullptr;
  base::RepeatingClosure take_over_callback_;
  base::RepeatingClosure return_callback_;
  std::unique_ptr<views::AnimationAbortHandle> effects_animation_;
  std::unique_ptr<views::AnimationAbortHandle> effects_fade_;
  std::unique_ptr<views::AnimationAbortHandle> dots_animation_;
  std::unique_ptr<views::AnimationAbortHandle> entrance_animation_;
};

#endif  // BRAVE_BROWSER_UI_VIEWS_AGENT_OVERLAY_AGENT_OVERLAY_VIEW_H_
