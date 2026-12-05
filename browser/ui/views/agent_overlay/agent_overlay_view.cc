/* Copyright (c) 2026 The Brave Authors. All rights reserved.
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this file,
 * You can obtain one at https://mozilla.org/MPL/2.0/. */

#include "brave/browser/ui/views/agent_overlay/agent_overlay_view.h"

#include <algorithm>
#include <iterator>
#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/time/time.h"
#include "brave/ui/color/nala/nala_color_id.h"
#include "cc/paint/paint_canvas.h"
#include "cc/paint/paint_flags.h"
#include "cc/paint/paint_recorder.h"
#include "cc/paint/paint_shader.h"
#include "components/grit/brave_components_strings.h"
#include "third_party/skia/include/core/SkBlendMode.h"
#include "third_party/skia/include/core/SkColor.h"
#include "third_party/skia/include/core/SkPoint.h"
#include "third_party/skia/include/core/SkRect.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/base/cursor/cursor.h"
#include "ui/base/cursor/mojom/cursor_type.mojom.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/ui_base_types.h"
#include "ui/color/color_provider.h"
#include "ui/compositor/layer.h"
#include "ui/events/event.h"
#include "ui/gfx/animation/animation.h"
#include "ui/gfx/animation/tween.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/font.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/geometry/transform.h"
#include "ui/views/animation/animation_builder.h"
#include "ui/views/background.h"
#include "ui/views/border.h"
#include "ui/views/controls/button/md_text_button.h"
#include "ui/views/controls/label.h"
#include "ui/views/layout/flex_layout_types.h"
#include "ui/views/layout/flex_layout_view.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/view_targeter.h"

namespace {

constexpr int kPillBottomMargin = 28;
constexpr int kPillSideMargin = 24;
constexpr float kPillRadius = 26;
constexpr int kMaxNameWidth = 240;
constexpr int kMaxActionWidth = 280;

// Glow hugging the window edge.
constexpr float kGlowDepth = 64;
constexpr float kGlowPeakAlpha = 0.9f;
// Dot grid that fades towards the page centre.
constexpr float kDotPitch = 8;
constexpr float kDotRadius = 1.15f;
constexpr float kDotsDepth = 170;
constexpr float kDotsPeakAlpha = 0.8f;

constexpr float kDotRestingOpacity = 0.55f;
constexpr float kDotDimOpacity = 0.25f;

SkColor ToSkColor(int rgb) {
  return SkColorSetRGB((rgb >> 16) & 0xff, (rgb >> 8) & 0xff, rgb & 0xff);
}

// Gradient stops for the configured colours, closed into a loop so the sweep
// has no seam. A single colour is a flat fill.
std::vector<SkColor4f> GradientStops(const std::vector<int>& colors) {
  std::vector<SkColor4f> stops;
  for (int color : colors) {
    stops.push_back(SkColor4f::FromColor(ToSkColor(color)));
  }
  stops.push_back(stops.front());
  return stops;
}

// Multiplies what the current layer holds by a mask that is opaque at the
// window edges and fades to nothing `depth` inwards. The four edge ramps
// accumulate, so corners come out brightest.
void ApplyEdgeFade(cc::PaintCanvas* canvas,
                   const gfx::Rect& bounds,
                   float depth,
                   float peak_alpha) {
  cc::PaintFlags mask_flags;
  mask_flags.setBlendMode(SkBlendMode::kDstIn);
  canvas->saveLayer(mask_flags);

  const SkColor4f colors[] = {SkColor4f{1, 1, 1, peak_alpha},
                              SkColor4f{1, 1, 1, peak_alpha * 0.3f},
                              SkColor4f{1, 1, 1, 0}};
  const SkScalar positions[] = {0.0f, 0.35f, 1.0f};
  const float w = bounds.width();
  const float h = bounds.height();
  auto ramp = [&](SkPoint from, SkPoint to, SkRect rect) {
    const SkPoint points[] = {from, to};
    cc::PaintFlags flags;
    flags.setShader(cc::PaintShader::MakeLinearGradient(
        points, colors, positions, static_cast<int>(std::size(colors)),
        SkTileMode::kClamp));
    canvas->drawRect(rect, flags);
  };
  ramp({0, 0}, {0, depth}, SkRect::MakeXYWH(0, 0, w, depth));
  ramp({0, h}, {0, h - depth}, SkRect::MakeXYWH(0, h - depth, w, depth));
  ramp({0, 0}, {depth, 0}, SkRect::MakeXYWH(0, 0, depth, h));
  ramp({w, 0}, {w - depth, 0}, SkRect::MakeXYWH(w - depth, 0, depth, h));
  canvas->restore();
}

}  // namespace

// Paints the edge glow and dot grid. Never handles input; the opacity of its
// layer is what animates, so the content is rasterised once per change.
class AgentOverlayEffectsView : public views::View {
  METADATA_HEADER(AgentOverlayEffectsView, views::View)

 public:
  AgentOverlayEffectsView(std::vector<int> colors,
                          bool glow_enabled,
                          bool dots_enabled)
      : colors_(std::move(colors)),
        glow_enabled_(glow_enabled),
        dots_enabled_(dots_enabled) {
    SetPaintToLayer();
    layer()->SetFillsBoundsOpaquely(false);
    SetCanProcessEventsWithinSubtree(false);
  }

  void SetColors(std::vector<int> colors) {
    colors_ = std::move(colors);
    SchedulePaint();
  }

  void SetEffects(bool glow_enabled, bool dots_enabled) {
    glow_enabled_ = glow_enabled;
    dots_enabled_ = dots_enabled;
    SchedulePaint();
  }

  void OnPaint(gfx::Canvas* canvas) override {
    const gfx::Rect bounds = GetLocalBounds();
    if (bounds.IsEmpty()) {
      return;
    }
    cc::PaintCanvas* paint_canvas = canvas->sk_canvas();
    if (glow_enabled_) {
      PaintGlow(paint_canvas, bounds);
    }
    if (dots_enabled_) {
      PaintDots(paint_canvas, bounds);
    }
  }

 private:
  void PaintGlow(cc::PaintCanvas* canvas, const gfx::Rect& bounds) {
    canvas->saveLayer(cc::PaintFlags());
    const std::vector<SkColor4f> stops = GradientStops(colors_);
    cc::PaintFlags fill;
    fill.setShader(cc::PaintShader::MakeSweepGradient(
        bounds.CenterPoint().x(), bounds.CenterPoint().y(), stops.data(),
        nullptr, static_cast<int>(stops.size()), SkTileMode::kClamp, 0, 360));
    canvas->drawRect(SkRect::MakeWH(bounds.width(), bounds.height()), fill);
    ApplyEdgeFade(canvas, bounds, kGlowDepth, kGlowPeakAlpha);
    canvas->restore();
  }

  void PaintDots(cc::PaintCanvas* canvas, const gfx::Rect& bounds) {
    cc::PaintRecorder recorder;
    cc::PaintCanvas* tile = recorder.beginRecording();
    cc::PaintFlags dot;
    dot.setAntiAlias(true);
    dot.setColor(ToSkColor(colors_.front()));
    const float inset = kDotPitch / 2 - kDotRadius;
    tile->drawOval(
        SkRect::MakeXYWH(inset, inset, kDotRadius * 2, kDotRadius * 2), dot);

    canvas->saveLayer(cc::PaintFlags());
    cc::PaintFlags fill;
    fill.setShader(cc::PaintShader::MakePaintRecord(
        recorder.finishRecordingAsPicture(),
        SkRect::MakeWH(kDotPitch, kDotPitch), SkTileMode::kRepeat,
        SkTileMode::kRepeat, nullptr));
    canvas->drawRect(SkRect::MakeWH(bounds.width(), bounds.height()), fill);
    ApplyEdgeFade(canvas, bounds, kDotsDepth, kDotsPeakAlpha);
    canvas->restore();
  }

  std::vector<int> colors_;
  bool glow_enabled_;
  bool dots_enabled_;
};

BEGIN_METADATA(AgentOverlayEffectsView)
END_METADATA

// One of the three activity dots in the pill.
class AgentOverlayDotView : public views::View {
  METADATA_HEADER(AgentOverlayDotView, views::View)

 public:
  explicit AgentOverlayDotView(int color) : color_(ToSkColor(color)) {
    SetPaintToLayer();
    layer()->SetFillsBoundsOpaquely(false);
    SetPreferredSize(gfx::Size(6, 6));
  }

  void SetColor(int color) {
    color_ = ToSkColor(color);
    SchedulePaint();
  }

  void OnPaint(gfx::Canvas* canvas) override {
    cc::PaintFlags flags;
    flags.setAntiAlias(true);
    flags.setColor(color_);
    canvas->DrawCircle(gfx::PointF(GetLocalBounds().CenterPoint()),
                       width() / 2.0f, flags);
  }

 private:
  SkColor color_;
};

BEGIN_METADATA(AgentOverlayDotView)
END_METADATA

// Two columns of dots the user drags to move the pill.
class AgentOverlayGripView : public views::View {
  METADATA_HEADER(AgentOverlayGripView, views::View)

 public:
  using DragCallback = base::RepeatingCallback<void(const gfx::Vector2d&)>;

  explicit AgentOverlayGripView(DragCallback on_drag)
      : on_drag_(std::move(on_drag)) {
    SetAccessibleRole(ax::mojom::Role::kGenericContainer);
    SetAccessibleName(l10n_util::GetStringUTF16(IDS_AGENT_OVERLAY_DRAG_HANDLE));
  }

  gfx::Size CalculatePreferredSize(
      const views::SizeBounds& /*available_size*/) const override {
    return gfx::Size(14, 28);
  }

  void OnPaint(gfx::Canvas* canvas) override {
    cc::PaintFlags flags;
    flags.setAntiAlias(true);
    flags.setColor(GetColorProvider()->GetColor(nala::kColorTextTertiary));
    const gfx::PointF center(GetLocalBounds().CenterPoint());
    for (int column = -1; column <= 1; column += 2) {
      for (int row = -1; row <= 1; ++row) {
        canvas->DrawCircle(
            gfx::PointF(center.x() + column * 2.75f, center.y() + row * 5.5f),
            1.4f, flags);
      }
    }
  }

  ui::Cursor GetCursor(const ui::MouseEvent& event) override {
    return ui::Cursor(ui::mojom::CursorType::kGrab);
  }

  bool OnMousePressed(const ui::MouseEvent& event) override {
    if (!event.IsOnlyLeftMouseButton()) {
      return false;
    }
    last_root_location_ = event.root_location();
    return true;
  }

  bool OnMouseDragged(const ui::MouseEvent& event) override {
    // The widget-relative location is stable while the pill (and with it this
    // grip) moves under the pointer.
    on_drag_.Run(event.root_location() - last_root_location_);
    last_root_location_ = event.root_location();
    return true;
  }

 private:
  DragCallback on_drag_;
  gfx::Point last_root_location_;
};

BEGIN_METADATA(AgentOverlayGripView)
END_METADATA

BEGIN_METADATA(AgentOverlayView)
END_METADATA

AgentOverlayView::AgentOverlayView(std::vector<int> colors,
                                   bool glow_enabled,
                                   bool dots_enabled,
                                   base::RepeatingClosure take_over,
                                   base::RepeatingClosure return_to_agent,
                                   base::RepeatingClosure stop)
    : colors_(std::move(colors)),
      glow_enabled_(glow_enabled),
      dots_enabled_(dots_enabled),
      take_over_callback_(std::move(take_over)),
      return_callback_(std::move(return_to_agent)) {
  CHECK(!colors_.empty());
  SetEventTargeter(std::make_unique<views::ViewTargeter>(this));
  SetAccessibleRole(ax::mojom::Role::kGroup);
  SetAccessibleName(
      l10n_util::GetStringUTF16(IDS_AGENT_OVERLAY_ACCESSIBLE_NAME));

  effects_view_ = AddChildView(std::make_unique<AgentOverlayEffectsView>(
      colors_, glow_enabled_, dots_enabled_));

  auto pill = std::make_unique<views::FlexLayoutView>();
  pill->SetOrientation(views::LayoutOrientation::kHorizontal);
  pill->SetCrossAxisAlignment(views::LayoutAlignment::kCenter);
  pill->SetInteriorMargin(gfx::Insets::TLBR(8, 8, 8, 12));
  pill->SetBackground(views::CreateRoundedRectBackground(
      nala::kColorContainerBackground, kPillRadius, /*thickness=*/1));
  pill->SetBorder(views::CreateRoundedRectBorder(1, kPillRadius,
                                                 nala::kColorDividerSubtle));
  pill->SetAccessibleRole(ax::mojom::Role::kToolbar);
  pill->SetAccessibleName(
      l10n_util::GetStringUTF16(IDS_AGENT_OVERLAY_ACCESSIBLE_NAME));
  pill->SetPaintToLayer();
  pill->layer()->SetFillsBoundsOpaquely(false);
  auto* pill_layout = AddChildView(std::move(pill));
  pill_ = pill_layout;

  auto* grip = pill_layout->AddChildView(
      std::make_unique<AgentOverlayGripView>(base::BindRepeating(
          &AgentOverlayView::MovePillBy, base::Unretained(this))));
  grip_view_ = grip;
  grip->SetProperty(views::kMarginsKey, gfx::Insets::TLBR(0, 0, 0, 6));

  auto activity = std::make_unique<views::FlexLayoutView>();
  activity->SetOrientation(views::LayoutOrientation::kHorizontal);
  activity->SetCrossAxisAlignment(views::LayoutAlignment::kCenter);
  activity->SetDefault(views::kMarginsKey, gfx::Insets::VH(0, 2));
  for (size_t i = 0; i < activity_dots_.size(); ++i) {
    activity_dots_[i] = activity->AddChildView(
        std::make_unique<AgentOverlayDotView>(colors_[i % colors_.size()]));
    activity_dots_[i]->layer()->SetOpacity(kDotRestingOpacity);
  }
  activity_view_ = pill_layout->AddChildView(std::move(activity));
  activity_view_->SetProperty(views::kMarginsKey,
                              gfx::Insets::TLBR(0, 0, 0, 12));

  auto* labels =
      pill_layout->AddChildView(std::make_unique<views::FlexLayoutView>());
  labels->SetOrientation(views::LayoutOrientation::kVertical);
  labels->SetProperty(views::kMarginsKey, gfx::Insets::TLBR(0, 0, 0, 16));
  labels->SetProperty(
      views::kFlexBehaviorKey,
      views::FlexSpecification(views::MinimumFlexSizeRule::kScaleToZero,
                               views::MaximumFlexSizeRule::kPreferred));

  // The pill paints on a transparent layer, so its text uses grayscale
  // antialiasing rather than subpixel.
  name_label_ = labels->AddChildView(std::make_unique<views::Label>());
  name_label_->SetSubpixelRenderingEnabled(false);
  name_label_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
  name_label_->SetEnabledColor(nala::kColorTextPrimary);
  name_label_->SetFontList(
      name_label_->font_list().DeriveWithSizeDelta(1).DeriveWithWeight(
          gfx::Font::Weight::SEMIBOLD));
  name_label_->SetElideBehavior(gfx::ELIDE_TAIL);
  name_label_->SetMaximumWidthSingleLine(kMaxNameWidth);

  action_label_ = labels->AddChildView(std::make_unique<views::Label>());
  action_label_->SetSubpixelRenderingEnabled(false);
  action_label_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
  action_label_->SetEnabledColor(nala::kColorTextSecondary);
  action_label_->SetFontList(
      action_label_->font_list().DeriveWithSizeDelta(-1));
  action_label_->SetElideBehavior(gfx::ELIDE_TAIL);
  action_label_->SetMaximumWidthSingleLine(kMaxActionWidth);
  action_label_->SetVisible(false);

  status_label_ = labels->AddChildView(std::make_unique<views::Label>());
  status_label_->SetSubpixelRenderingEnabled(false);
  status_label_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
  status_label_->SetFontList(
      status_label_->font_list().DeriveWithSizeDelta(-1).DeriveWithWeight(
          gfx::Font::Weight::MEDIUM));
  status_label_->SetElideBehavior(gfx::ELIDE_TAIL);
  status_label_->SetMaximumWidthSingleLine(kMaxActionWidth);

  takeover_button_ =
      pill_layout->AddChildView(std::make_unique<views::MdTextButton>(
          base::BindRepeating(
              [](AgentOverlayView* view) {
                (view->user_action_ ? view->return_callback_
                                    : view->take_over_callback_)
                    .Run();
              },
              base::Unretained(this)),
          l10n_util::GetStringUTF16(IDS_AGENT_SPACE_TAKE_OVER_BUTTON)));
  takeover_button_->SetStyle(ui::ButtonStyle::kTonal);
  takeover_button_->SetCornerRadius(16);
  takeover_button_->SetProperty(views::kMarginsKey,
                                gfx::Insets::TLBR(0, 0, 0, 4));

  stop_button_ =
      pill_layout->AddChildView(std::make_unique<views::MdTextButton>(
          std::move(stop),
          l10n_util::GetStringUTF16(IDS_AGENT_SPACE_STOP_BUTTON)));
  stop_button_->SetStyle(ui::ButtonStyle::kText);
  stop_button_->SetCornerRadius(16);
  stop_button_->SetEnabledTextColors(nala::kColorSystemfeedbackErrorText);

  ApplyColors();
}

AgentOverlayView::~AgentOverlayView() = default;

void AgentOverlayView::ApplyColors() {
  status_label_->SetEnabledColor(ToSkColor(colors_.front()));
  for (size_t i = 0; i < activity_dots_.size(); ++i) {
    activity_dots_[i]->SetColor(colors_[i % colors_.size()]);
  }
}

void AgentOverlayView::SetSpace(std::u16string name,
                                std::u16string status,
                                std::u16string action_summary,
                                bool user_action) {
  user_action_ = user_action;
  name_label_->SetText(std::move(name));
  name_label_->SetTooltipText(std::u16string(name_label_->GetText()));
  action_label_->SetText(std::move(action_summary));
  action_label_->SetVisible(!action_label_->GetText().empty());
  action_label_->SetTooltipText(std::u16string(action_label_->GetText()));
  status_label_->SetText(std::move(status));
  takeover_button_->SetText(l10n_util::GetStringUTF16(
      user_action ? IDS_AGENT_SPACE_RETURN_BUTTON
                  : IDS_AGENT_SPACE_TAKE_OVER_BUTTON));
  SetAgentEffectsShown(!user_action);
  InvalidateLayout();
}

bool AgentOverlayView::AreEffectsShownForTesting() const {
  return effects_view_->GetVisible() && activity_view_->GetVisible();
}

void AgentOverlayView::SetAgentEffectsShown(bool shown) {
  activity_view_->SetVisible(shown);
  if (shown == effects_shown_) {
    return;
  }
  effects_shown_ = shown;
  effects_fade_.reset();
  if (shown) {
    effects_view_->SetVisible(true);
    // With motion the glow eases back in through the pulse that SetAnimating
    // starts next; without it, it simply returns.
    const bool eases_in = !gfx::Animation::PrefersReducedMotion() &&
                          (glow_enabled_ || dots_enabled_);
    effects_view_->layer()->SetOpacity(eases_in ? 0.0f : 1.0f);
    return;
  }
  StopEffectsAnimation();
  if (gfx::Animation::PrefersReducedMotion()) {
    effects_view_->SetVisible(false);
    return;
  }
  views::AnimationBuilder builder;
  effects_fade_ = builder.GetAbortHandle();
  builder
      .OnEnded(base::BindOnce(
          [](AgentOverlayView* view) {
            // The fade finished with the user still in control.
            view->effects_view_->SetVisible(false);
          },
          base::Unretained(this)))
      .Once()
      .SetDuration(base::Milliseconds(200))
      .SetOpacity(effects_view_, 0.0f, gfx::Tween::EASE_OUT);
}

void AgentOverlayView::SetColors(std::vector<int> colors) {
  CHECK(!colors.empty());
  colors_ = std::move(colors);
  effects_view_->SetColors(colors_);
  ApplyColors();
}

void AgentOverlayView::SetStatus(std::u16string status) {
  status_label_->SetText(std::move(status));
  InvalidateLayout();
}

views::View* AgentOverlayView::GetGripForTesting() const {
  return grip_view_;
}

std::u16string AgentOverlayView::GetStatusForTesting() const {
  return std::u16string(status_label_->GetText());
}

void AgentOverlayView::SetEffects(bool glow_enabled, bool dots_enabled) {
  glow_enabled_ = glow_enabled;
  dots_enabled_ = dots_enabled;
  effects_view_->SetEffects(glow_enabled_, dots_enabled_);
  if (!glow_enabled_ && !dots_enabled_) {
    StopEffectsAnimation();
  }
}

void AgentOverlayView::SetAnimating(bool agent_control) {
  const bool animate =
      GetVisible() && agent_control && !gfx::Animation::PrefersReducedMotion();
  if (!animate) {
    StopEffectsAnimation();
    StopDotsAnimation();
    return;
  }
  if (glow_enabled_ || dots_enabled_) {
    StartEffectsAnimation();
  }
  StartDotsAnimation();
}

void AgentOverlayView::StartEffectsAnimation() {
  if (effects_animation_) {
    return;
  }
  views::AnimationBuilder builder;
  effects_animation_ = builder.GetAbortHandle();
  builder.Repeatedly()
      .SetDuration(base::Milliseconds(1600))
      .SetOpacity(effects_view_, 0.55f, gfx::Tween::EASE_IN_OUT)
      .Then()
      .SetDuration(base::Milliseconds(1600))
      .SetOpacity(effects_view_, 1.0f, gfx::Tween::EASE_IN_OUT);
}

void AgentOverlayView::StopEffectsAnimation() {
  effects_animation_.reset();
  if (effects_shown_) {
    effects_view_->layer()->SetOpacity(1.0f);
  }
}

void AgentOverlayView::StartDotsAnimation() {
  if (dots_animation_) {
    return;
  }
  // A wave: each dot brightens in turn while the others rest dimmed.
  views::AnimationBuilder builder;
  dots_animation_ = builder.GetAbortHandle();
  views::AnimationSequenceBlock* block = &builder.Repeatedly();
  for (size_t lit = 0; lit < activity_dots_.size(); ++lit) {
    block->SetDuration(base::Milliseconds(260));
    for (size_t i = 0; i < activity_dots_.size(); ++i) {
      block->SetOpacity(activity_dots_[i], i == lit ? 1.0f : kDotDimOpacity,
                        gfx::Tween::EASE_IN_OUT);
    }
    block = &block->Then();
  }
  // A short rest with every dot dimmed before the wave restarts.
  block->SetDuration(base::Milliseconds(260));
  for (auto& dot : activity_dots_) {
    block->SetOpacity(dot, kDotDimOpacity, gfx::Tween::EASE_IN_OUT);
  }
}

void AgentOverlayView::StopDotsAnimation() {
  dots_animation_.reset();
  for (auto& dot : activity_dots_) {
    dot->layer()->SetOpacity(kDotRestingOpacity);
  }
}

void AgentOverlayView::PlayEntrance() {
  entrance_animation_.reset();
  if (gfx::Animation::PrefersReducedMotion()) {
    pill_->layer()->SetOpacity(1.0f);
    pill_->layer()->SetTransform(gfx::Transform());
    return;
  }
  pill_->layer()->SetOpacity(0.0f);
  pill_->layer()->SetTransform(gfx::Transform::MakeTranslation(0, 14));
  views::AnimationBuilder builder;
  entrance_animation_ = builder.GetAbortHandle();
  builder.Once()
      .SetDuration(base::Milliseconds(260))
      .SetOpacity(pill_, 1.0f, gfx::Tween::EASE_OUT)
      .SetTransform(pill_, gfx::Transform(), gfx::Tween::EASE_OUT);
}

void AgentOverlayView::VisibilityChanged(views::View* starting_from,
                                         bool is_visible) {
  views::View::VisibilityChanged(starting_from, is_visible);
  if (starting_from != this) {
    return;
  }
  if (is_visible) {
    PlayEntrance();
  } else {
    StopEffectsAnimation();
    StopDotsAnimation();
  }
}

void AgentOverlayView::ResetPosition() {
  drag_offset_ = gfx::Vector2d();
  InvalidateLayout();
}

void AgentOverlayView::MovePillBy(const gfx::Vector2d& delta) {
  drag_offset_ += delta;
  InvalidateLayout();
}

void AgentOverlayView::Layout(PassKey) {
  effects_view_->SetBoundsRect(GetLocalBounds());

  const int max_width = std::max(0, width() - 2 * kPillSideMargin);
  gfx::Size size = pill_->GetPreferredSize(views::SizeBounds(max_width, {}));
  size.set_width(std::min(size.width(), max_width));
  size.set_height(std::min(size.height(), height()));

  gfx::Point origin((width() - size.width()) / 2,
                    height() - size.height() - kPillBottomMargin);
  origin += drag_offset_;
  origin.set_x(std::clamp(origin.x(), 0, std::max(0, width() - size.width())));
  origin.set_y(
      std::clamp(origin.y(), 0, std::max(0, height() - size.height())));
  // Keep the clamped position so the pill doesn't snap back after the window
  // shrinks and grows again.
  drag_offset_ =
      origin - gfx::Point((width() - size.width()) / 2,
                          height() - size.height() - kPillBottomMargin);
  pill_bounds_ = gfx::Rect(origin, size);
  pill_->SetBoundsRect(pill_bounds_);
}

void AgentOverlayView::OnBoundsChanged(const gfx::Rect& previous_bounds) {
  InvalidateLayout();
}

bool AgentOverlayView::DoesIntersectRect(const views::View* target,
                                         const gfx::Rect& rect) const {
  // Only the pill takes input; the glow and dots leave the page interactive.
  if (target == this) {
    return pill_bounds_.Intersects(rect);
  }
  return views::ViewTargeterDelegate::DoesIntersectRect(target, rect);
}
