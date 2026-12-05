/* Copyright (c) 2026 The Brave Authors. All rights reserved.
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this file,
 * You can obtain one at https://mozilla.org/MPL/2.0/. */

#include "brave/browser/ui/views/workspaces/agent_space_card_view.h"

#if BUILDFLAG(ENABLE_BRAVE_AI_CHAT_AGENT_PROFILE)
#include <algorithm>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include "base/functional/bind.h"
#include "base/strings/string_number_conversions.h"
#include "base/values.h"
#include "brave/browser/ai_chat/external_agent_task_registry_factory.h"
#include "brave/ui/color/nala/nala_color_id.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/thumbnails/thumbnail_tab_helper.h"
#include "components/grit/brave_components_strings.h"
#include "components/prefs/pref_service.h"
#include "ui/base/base_window.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/models/image_model.h"
#include "ui/compositor/layer.h"
#include "ui/gfx/font.h"
#include "ui/gfx/geometry/rounded_corners_f.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/views/background.h"
#include "ui/views/border.h"
#include "ui/views/controls/button/md_text_button.h"
#include "ui/views/controls/image_view.h"
#include "ui/views/controls/label.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/layout/flex_layout_types.h"
#include "ui/views/layout/flex_layout_view.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/widget/widget.h"

namespace workspaces {
namespace {

constexpr char kAgentColorsPref[] = "brave.ai_chat.agent_overlay.agent_colors";
constexpr char kUserColorsPref[] =
    "brave.ai_chat.agent_overlay.user_action_colors";
constexpr std::string_view kDefaultAgentAccent = "FA7250";
constexpr std::string_view kDefaultUserAccent = "FFB020";

constexpr int kFrameBorder = 2;
constexpr float kFrameRadius = 14;
constexpr int kHoverMargin = 10;

// The first colour of the configured overlay list, so cards match the overlay
// the user has set up; falls back to the default when the pref is missing or
// holds something that isn't '#RRGGBB'.
SkColor AccentColor(Profile* profile, bool user_action) {
  const char* pref_name = user_action ? kUserColorsPref : kAgentColorsPref;
  const std::string_view fallback =
      user_action ? kDefaultUserAccent : kDefaultAgentAccent;
  unsigned int rgb = 0;
  const auto* pref = profile->GetPrefs()->FindPreference(pref_name);
  if (pref && pref->GetType() == base::Value::Type::LIST) {
    const auto& list = profile->GetPrefs()->GetList(pref_name);
    if (!list.empty() && list.front().is_string()) {
      const std::string& value = list.front().GetString();
      if (value.size() == 7 && value[0] == '#' &&
          base::HexStringToUInt(value.substr(1), &rgb)) {
        return SkColorSetRGB((rgb >> 16) & 0xff, (rgb >> 8) & 0xff, rgb & 0xff);
      }
    }
  }
  base::HexStringToUInt(fallback, &rgb);
  return SkColorSetRGB((rgb >> 16) & 0xff, (rgb >> 8) & 0xff, rgb & 0xff);
}

// 16:9 frame that shows a space's live thumbnail with an accent outline and
// a control strip that appears on hover.
class ThumbnailFrame : public views::View {
  METADATA_HEADER(ThumbnailFrame, views::View)

 public:
  ThumbnailFrame() = default;

  void SetContent(views::ImageView* image, views::View* hover_controls) {
    image_ = image;
    controls_ = hover_controls;
  }

  // Always 16:9, sized from the width the parent offers.
  gfx::Size CalculatePreferredSize(
      const views::SizeBounds& available_size) const override {
    const int width = available_size.width().value_or(320);
    return gfx::Size(width, width * 9 / 16);
  }

  void Layout(PassKey) override {
    const gfx::Rect inner = GetLocalBounds();
    gfx::Rect image_bounds = inner;
    image_bounds.Inset(kFrameBorder);
    image_->SetBoundsRect(image_bounds);
    image_->SetImageSize(image_bounds.size());

    const gfx::Size controls_size = controls_->GetPreferredSize(
        views::SizeBounds(image_bounds.width() - 2 * kHoverMargin, {}));
    controls_->SetBoundsRect(
        gfx::Rect(gfx::Point((width() - controls_size.width()) / 2,
                             height() - controls_size.height() - kHoverMargin),
                  controls_size));
  }

 private:
  raw_ptr<views::ImageView> image_ = nullptr;
  raw_ptr<views::View> controls_ = nullptr;
};

BEGIN_METADATA(ThumbnailFrame)
END_METADATA

void StyleLabel(views::Label* label,
                ui::ColorId color,
                int size_delta,
                gfx::Font::Weight weight) {
  label->SetHorizontalAlignment(gfx::ALIGN_LEFT);
  label->SetEnabledColor(color);
  label->SetFontList(label->font_list()
                         .DeriveWithSizeDelta(size_delta)
                         .DeriveWithWeight(weight));
}

}  // namespace

void ActivateAgentSpace(Profile* profile, int task_id, views::Widget* widget) {
  auto* registry =
      ai_chat::ExternalAgentTaskRegistryFactory::GetForProfile(profile);
  if (!registry) {
    return;
  }
  for (const auto& space : registry->GetSpaces()) {
    if (space.id.value() != task_id || space.tabs.empty()) {
      continue;
    }
    auto* tab = space.tabs.front().Get();
    auto* browser = tab ? tab->GetBrowserWindowInterface() : nullptr;
    if (!browser || !browser->GetTabStripModel() || !browser->GetWindow()) {
      return;
    }
    if (widget) {
      widget->Close();
    }
    browser->GetTabStripModel()->ActivateTab(tab);
    browser->GetWindow()->Activate();
    return;
  }
}

AgentSpaceCardView::AgentSpaceCardView(
    Profile* profile,
    ai_chat::ExternalAgentTaskRegistry::Space space)
    : profile_(profile), task_id_(space.id.value()), state_(space.state) {
  using SpaceState = ai_chat::ExternalAgentTaskRegistry::SpaceState;
  const bool running = state_ == SpaceState::kAgentControl;
  const bool user_action = state_ == SpaceState::kUserControl;
  const bool stopped = state_ == SpaceState::kUserOwned;
  const SkColor accent = AccentColor(profile, user_action);

  // Children, in order: the thumbnail frame, the status row and an optional
  // action line; Layout() stacks them.

  // Thumbnail, outlined in the accent colour while the space is live.
  auto frame = std::make_unique<ThumbnailFrame>();
  frame->SetBackground(views::CreateRoundedRectBackground(
      nala::kColorContainerBackground, kFrameRadius, kFrameBorder));
  frame->SetBorder(views::CreateRoundedRectBorder(
      kFrameBorder, kFrameRadius,
      stopped ? ui::ColorVariant(nala::kColorDividerSubtle)
              : ui::ColorVariant(accent)));

  auto* image = frame->AddChildView(std::make_unique<views::ImageView>());
  thumbnail_view_ = image;
  image->SetPaintToLayer();
  image->layer()->SetFillsBoundsOpaquely(false);
  image->layer()->SetRoundedCornerRadius(
      gfx::RoundedCornersF(kFrameRadius - kFrameBorder));

  auto controls = std::make_unique<views::FlexLayoutView>();
  controls->SetOrientation(views::LayoutOrientation::kHorizontal);
  controls->SetCrossAxisAlignment(views::LayoutAlignment::kCenter);
  controls->SetInteriorMargin(gfx::Insets::TLBR(4, 6, 4, 6));
  controls->SetDefault(views::kMarginsKey, gfx::Insets::VH(0, 2));
  controls->SetBackground(
      views::CreateRoundedRectBackground(nala::kColorContainerBackground, 20));
  controls->SetVisible(false);
  actions_ = controls.get();
  if (!stopped) {
    auto* control_button =
        controls->AddChildView(std::make_unique<views::MdTextButton>(
            base::BindRepeating(&AgentSpaceCardView::OnControl,
                                weak_factory_.GetWeakPtr()),
            l10n_util::GetStringUTF16(user_action
                                          ? IDS_AGENT_SPACE_RETURN_BUTTON
                                          : IDS_AGENT_SPACE_TAKE_OVER_BUTTON)));
    control_button->SetStyle(ui::ButtonStyle::kTonal);
    control_button->SetCornerRadius(16);
    auto* stop_button =
        controls->AddChildView(std::make_unique<views::MdTextButton>(
            base::BindRepeating(&AgentSpaceCardView::OnStop,
                                weak_factory_.GetWeakPtr()),
            l10n_util::GetStringUTF16(IDS_AGENT_SPACE_STOP_BUTTON)));
    stop_button->SetStyle(ui::ButtonStyle::kText);
    stop_button->SetCornerRadius(16);
    stop_button->SetEnabledTextColors(nala::kColorSystemfeedbackErrorText);
  }
  frame->SetContent(image, frame->AddChildView(std::move(controls)));
  AddChildView(std::move(frame));

  // Status chip and task name.
  auto* row = AddChildView(std::make_unique<views::FlexLayoutView>());
  row->SetOrientation(views::LayoutOrientation::kHorizontal);
  row->SetCrossAxisAlignment(views::LayoutAlignment::kCenter);
  row->SetInteriorMargin(gfx::Insets::VH(0, 2));

  int status_id = IDS_AGENT_OVERVIEW_STOPPED_CHIP;
  if (running) {
    status_id = IDS_AGENT_SPACE_RUNNING;
  } else if (user_action) {
    status_id = IDS_AGENT_SPACE_TAKEOVER;
  }
  auto* chip = row->AddChildView(
      std::make_unique<views::Label>(l10n_util::GetStringUTF16(status_id)));
  chip->SetSubpixelRenderingEnabled(false);
  chip->SetBorder(views::CreateEmptyBorder(gfx::Insets::VH(2, 8)));
  if (stopped) {
    StyleLabel(chip, nala::kColorTextSecondary, -1, gfx::Font::Weight::MEDIUM);
    chip->SetBackground(
        views::CreateRoundedRectBackground(nala::kColorContainerHighlight, 10));
  } else {
    StyleLabel(chip, nala::kColorTextPrimary, -1, gfx::Font::Weight::MEDIUM);
    chip->SetEnabledColor(accent);
    chip->SetBackground(
        views::CreateRoundedRectBackground(SkColorSetA(accent, 0x2e), 10));
  }
  chip->SetProperty(views::kMarginsKey, gfx::Insets::TLBR(0, 0, 0, 8));

  auto* name = row->AddChildView(std::make_unique<views::Label>(space.name));
  StyleLabel(name, nala::kColorTextPrimary, 0, gfx::Font::Weight::MEDIUM);
  name->SetElideBehavior(gfx::ELIDE_TAIL);
  name->SetTooltipText(space.name);
  name->SetProperty(
      views::kFlexBehaviorKey,
      views::FlexSpecification(views::MinimumFlexSizeRule::kScaleToZero,
                               views::MaximumFlexSizeRule::kUnbounded));

  if (!space.action_summary.empty()) {
    auto* action =
        AddChildView(std::make_unique<views::Label>(space.action_summary));
    StyleLabel(action, nala::kColorTextSecondary, -1,
               gfx::Font::Weight::NORMAL);
    action->SetElideBehavior(gfx::ELIDE_TAIL);
    action->SetBorder(views::CreateEmptyBorder(gfx::Insets::VH(0, 2)));
    action->SetTooltipText(space.action_summary);
  }

  if (!space.tabs.empty()) {
    if (auto* helper = ThumbnailTabHelper::From(space.tabs.front().Get())) {
      auto thumbnail_image = helper->thumbnail();
      thumbnail_subscription_ = thumbnail_image->Subscribe();
      thumbnail_subscription_->SetSizeHint(gfx::Size(320, 180));
      thumbnail_subscription_->SetUncompressedImageCallback(base::BindRepeating(
          [](base::WeakPtr<AgentSpaceCardView> card, gfx::ImageSkia image) {
            if (card && card->thumbnail_view_) {
              card->thumbnail_view_->SetImage(
                  ui::ImageModel::FromImageSkia(std::move(image)));
            }
          },
          weak_factory_.GetWeakPtr()));
      thumbnail_image->RequestThumbnailImage();
    }
  }
}

AgentSpaceCardView::~AgentSpaceCardView() = default;

namespace {
constexpr int kRowGap = 8;
constexpr int kActionGap = 2;
}  // namespace

int AgentSpaceCardView::CalculateHeightForWidth(int width) const {
  // The thumbnail frame is always 16:9; the status row and the action line
  // keep their natural height.
  int height = width * 9 / 16;
  for (size_t i = 1; i < children().size(); ++i) {
    const views::View* child = children()[i];
    if (child->GetVisible()) {
      height += (i == 1 ? kRowGap : kActionGap) +
                child->GetPreferredSize(views::SizeBounds(width, {})).height();
    }
  }
  return height;
}

gfx::Size AgentSpaceCardView::CalculatePreferredSize(
    const views::SizeBounds& available_size) const {
  const int width = available_size.width().value_or(320);
  return gfx::Size(width, CalculateHeightForWidth(width));
}

void AgentSpaceCardView::Layout(PassKey) {
  const int card_width = width();
  int y = card_width * 9 / 16;
  children()[0]->SetBounds(0, 0, card_width, y);
  for (size_t i = 1; i < children().size(); ++i) {
    views::View* child = children()[i];
    if (!child->GetVisible()) {
      continue;
    }
    y += (i == 1 ? kRowGap : kActionGap);
    const int child_height =
        child->GetPreferredSize(views::SizeBounds(card_width, {})).height();
    child->SetBounds(0, y, card_width, child_height);
    y += child_height;
  }
}

bool AgentSpaceCardView::OnMousePressed(const ui::MouseEvent& event) {
  ActivateAgentSpace(profile_, task_id_, GetWidget());
  return true;
}

void AgentSpaceCardView::OnControl() {
  auto* registry =
      ai_chat::ExternalAgentTaskRegistryFactory::GetForProfile(profile_);
  if (!registry) {
    return;
  }
  if (state_ == ai_chat::ExternalAgentTaskRegistry::SpaceState::kUserControl) {
    registry->ResumeFromUser(actor::TaskId(task_id_));
  } else if (state_ ==
             ai_chat::ExternalAgentTaskRegistry::SpaceState::kAgentControl) {
    registry->PauseForUser(actor::TaskId(task_id_));
  }
}

void AgentSpaceCardView::OnStop() {
  if (auto* registry =
          ai_chat::ExternalAgentTaskRegistryFactory::GetForProfile(profile_)) {
    registry->StopForUser(actor::TaskId(task_id_));
  }
}

void AgentSpaceCardView::OnMouseEntered(const ui::MouseEvent& event) {
  views::View::OnMouseEntered(event);
  actions_->SetVisible(true);
}

void AgentSpaceCardView::OnMouseExited(const ui::MouseEvent& event) {
  views::View::OnMouseExited(event);
  actions_->SetVisible(false);
}

BEGIN_METADATA(AgentSpaceCardView)
END_METADATA

}  // namespace workspaces
#endif
