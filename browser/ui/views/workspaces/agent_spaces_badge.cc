// Copyright (c) 2026 The Brave Authors. All rights reserved.
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this file,
// You can obtain one at https://mozilla.org/MPL/2.0/.

#include "brave/browser/ui/views/workspaces/agent_spaces_badge.h"

#if BUILDFLAG(ENABLE_BRAVE_AI_CHAT_AGENT_PROFILE)

#include <algorithm>

#include "base/functional/bind.h"
#include "base/strings/string_number_conversions.h"
#include "brave/grit/brave_generated_resources.h"
#include "brave/ui/color/nala/nala_color_id.h"
#include "cc/paint/paint_flags.h"
#include "components/grit/brave_components_strings.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/color/color_provider.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/color_utils.h"
#include "ui/gfx/font.h"
#include "ui/gfx/font_list.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/views/controls/button/button.h"

namespace workspaces {

namespace {
constexpr float kRingWidth = 2.0f;
// The circle sits inside the button with a little room, like Ego's.
constexpr int kInset = 2;
}  // namespace

BEGIN_METADATA(AgentSpacesBadge)
END_METADATA

// static
AgentSpacesBadge* AgentSpacesBadge::AttachTo(views::Button* button) {
  return button->AddChildView(std::make_unique<AgentSpacesBadge>(button));
}

AgentSpacesBadge::AgentSpacesBadge(views::Button* button)
    : button_(button), ring_color_(nala::kColorIconDefault) {
  SetVisible(false);
  observation_.Observe(button_);
  model_ = std::make_unique<AgentSpacesModel>(base::BindRepeating(
      &AgentSpacesBadge::Refresh, weak_factory_.GetWeakPtr()));
  Refresh();
}

AgentSpacesBadge::~AgentSpacesBadge() = default;

bool AgentSpacesBadge::GetCanProcessEventsWithinSubtree() const {
  // Every click goes to the Spaces button underneath.
  return false;
}

void AgentSpacesBadge::Refresh() {
  size_t live = 0;
  size_t waiting = 0;
  bool have_ring = false;
  // Every space counts, the user's own included, so the number is the one the
  // overview shows.
  for (const auto& entry : model_->GetEntries()) {
    ++live;
    if (entry.NeedsAttention()) {
      ++waiting;
    } else if (!have_ring) {
      ring_color_ = entry.StatusColor();
      have_ring = true;
    }
  }
  attention_ = waiting > 0;
  count_text_ = live > 0 ? base::NumberToString16(live) : std::u16string();
  SetVisible(live > 0);
  if (live == 0) {
    button_->SetTooltipText(
        l10n_util::GetStringUTF16(IDS_TOOLTIP_WORKSPACES_BUTTON));
  } else {
    button_->SetTooltipText(
        attention_
            ? l10n_util::GetStringFUTF16(
                  IDS_AGENT_SPACES_BADGE_TOOLTIP_ATTENTION,
                  base::NumberToString16(live), base::NumberToString16(waiting))
            : l10n_util::GetStringFUTF16(IDS_AGENT_SPACES_BADGE_TOOLTIP,
                                         base::NumberToString16(live)));
  }
  Position();
  SchedulePaint();
}

void AgentSpacesBadge::Position() {
  SetBoundsRect(gfx::Rect(button_->size()));
}

void AgentSpacesBadge::OnViewBoundsChanged(views::View*) {
  Position();
}

void AgentSpacesBadge::OnPaint(gfx::Canvas* canvas) {
  if (count_text_.empty()) {
    return;
  }
  const ui::ColorProvider* provider = GetColorProvider();
  gfx::RectF area(GetLocalBounds());
  // A circle, as large as fits in the button.
  const float diameter = std::min(area.width(), area.height()) - 2 * kInset;
  area.ClampToCenteredSize(gfx::SizeF(diameter, diameter));
  const gfx::PointF center = area.CenterPoint();
  const float radius = diameter / 2;

  // The disc hides the button's own icon: quiet grey, or the warning colour
  // while a space waits for the user.
  const SkColor fill =
      attention_ ? provider->GetColor(nala::kColorSystemfeedbackWarningIcon)
                 : provider->GetColor(nala::kColorContainerHighlight);
  cc::PaintFlags flags;
  flags.setAntiAlias(true);
  flags.setStyle(cc::PaintFlags::kFill_Style);
  flags.setColor(fill);
  canvas->DrawCircle(center, radius, flags);

  // The ring: the agent colour while spaces run; darker than the disc while
  // one needs the user.
  const SkColor ring = attention_
                           ? color_utils::AlphaBlend(SK_ColorBLACK, fill, 0.25f)
                           : ring_color_.ResolveToSkColor(provider);
  flags.setStyle(cc::PaintFlags::kStroke_Style);
  flags.setStrokeWidth(kRingWidth);
  flags.setColor(ring);
  canvas->DrawCircle(center, radius - kRingWidth / 2, flags);

  // Whatever the theme makes of the warning colour, the number stays legible.
  const SkColor ink = attention_ ? color_utils::GetColorWithMaxContrast(fill)
                                 : provider->GetColor(nala::kColorTextPrimary);
  const gfx::FontList font =
      gfx::FontList().Derive(0, gfx::Font::NORMAL, gfx::Font::Weight::SEMIBOLD);
  canvas->DrawStringRectWithFlags(count_text_, font, ink, GetLocalBounds(),
                                  gfx::Canvas::TEXT_ALIGN_CENTER);
}

}  // namespace workspaces

#endif  // BUILDFLAG(ENABLE_BRAVE_AI_CHAT_AGENT_PROFILE)
