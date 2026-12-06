/* Copyright (c) 2026 The Brave Authors. All rights reserved.
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this file,
 * You can obtain one at https://mozilla.org/MPL/2.0/. */

#include "brave/browser/ui/views/workspaces/agent_space_menu_row.h"

#if BUILDFLAG(ENABLE_BRAVE_AI_CHAT_AGENT_PROFILE)
#include <utility>

#include "base/functional/bind.h"
#include "base/time/time.h"
#include "brave/ui/color/nala/nala_color_id.h"
#include "components/grit/brave_components_strings.h"
#include "ui/base/cursor/cursor.h"
#include "ui/base/cursor/mojom/cursor_type.mojom.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/events/event.h"
#include "ui/gfx/font.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/views/background.h"
#include "ui/views/controls/button/md_text_button.h"
#include "ui/views/controls/label.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/view_class_properties.h"

namespace workspaces {
namespace {

constexpr int kRowRadius = 10;
constexpr int kDotSize = 8;
constexpr int kTextIndent = kDotSize + 8;
constexpr base::TimeDelta kRefusalDuration = base::Seconds(4);

}  // namespace

BEGIN_METADATA(AgentSpaceMenuRow)
END_METADATA

AgentSpaceMenuRow::AgentSpaceMenuRow(Entry entry,
                                     BrowserWindowInterface* from,
                                     base::RepeatingClosure on_opened)
    : entry_(std::move(entry)), from_(from), on_opened_(std::move(on_opened)) {
  using SpaceState = ai_chat::ExternalAgentTaskRegistry::SpaceState;
  set_context_menu_controller(this);
  // The row's hover tint covers its buttons too.
  SetNotifyEnterExitOnChild(true);
  if (entry_.NeedsAttention()) {
    SetBackground(views::CreateRoundedRectBackground(
        nala::kColorSystemfeedbackWarningBackground, kRowRadius));
  }
  auto* layout = SetLayoutManager(std::make_unique<views::BoxLayout>(
      views::BoxLayout::Orientation::kVertical, gfx::Insets::VH(8, 10), 2));
  layout->set_cross_axis_alignment(
      views::BoxLayout::CrossAxisAlignment::kStretch);

  auto* title_row = AddChildView(std::make_unique<views::View>());
  auto* title_layout =
      title_row->SetLayoutManager(std::make_unique<views::BoxLayout>(
          views::BoxLayout::Orientation::kHorizontal));
  title_layout->set_cross_axis_alignment(
      views::BoxLayout::CrossAxisAlignment::kCenter);
  auto* dot = title_row->AddChildView(std::make_unique<views::View>());
  dot->SetPreferredSize(gfx::Size(kDotSize, kDotSize));
  dot->SetBackground(
      views::CreateRoundedRectBackground(entry_.StatusColor(), kDotSize / 2));
  dot->SetProperty(views::kMarginsKey, gfx::Insets::TLBR(0, 0, 0, 8));
  auto* name = title_row->AddChildView(std::make_unique<views::Label>());
  // The menu is a translucent window: subpixel text needs an opaque backdrop.
  name->SetSubpixelRenderingEnabled(false);
  name->SetText(entry_.space.name);
  name->SetTooltipText(entry_.space.name);
  name->SetHorizontalAlignment(gfx::ALIGN_LEFT);
  name->SetElideBehavior(gfx::ELIDE_TAIL);
  name->SetEnabledColor(nala::kColorTextPrimary);
  name->SetFontList(
      name->font_list().DeriveWithWeight(gfx::Font::Weight::SEMIBOLD));
  title_layout->SetFlexForView(name, 1);

  subtitle_ = AddChildView(std::make_unique<views::Label>());
  subtitle_->SetSubpixelRenderingEnabled(false);
  subtitle_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
  // What the agent is doing, or why it needs the user, is worth two lines.
  subtitle_->SetMultiLine(true);
  subtitle_->SetMaxLines(2);
  subtitle_->SetEnabledColor(nala::kColorTextSecondary);
  subtitle_->SetFontList(subtitle_->font_list().DeriveWithSizeDelta(-1));
  subtitle_->SetProperty(views::kMarginsKey,
                         gfx::Insets::TLBR(2, kTextIndent, 0, 0));
  RefreshSubtitle();

  // Nothing is left to control once a space was stopped.
  if (entry_.space.state != SpaceState::kUserOwned) {
    auto* actions = AddChildView(std::make_unique<views::View>());
    actions->SetLayoutManager(std::make_unique<views::BoxLayout>(
        views::BoxLayout::Orientation::kHorizontal, gfx::Insets(), 6));
    actions->SetProperty(views::kMarginsKey,
                         gfx::Insets::TLBR(6, kTextIndent - 6, 0, 0));
    const bool resume = entry_.space.state == SpaceState::kUserControl;
    auto* control = actions->AddChildView(std::make_unique<views::MdTextButton>(
        base::BindRepeating(&AgentSpaceMenuRow::OnControl,
                            base::Unretained(this)),
        l10n_util::GetStringUTF16(resume ? IDS_AGENT_SPACE_RETURN_BUTTON
                                         : IDS_AGENT_SPACE_TAKE_OVER_BUTTON)));
    control->SetStyle(ui::ButtonStyle::kTonal);
    control->SetCornerRadius(14);
    auto* stop = actions->AddChildView(std::make_unique<views::MdTextButton>(
        base::BindRepeating(&AgentSpaceMenuRow::OnStop, base::Unretained(this)),
        l10n_util::GetStringUTF16(IDS_AGENT_SPACE_STOP_BUTTON)));
    stop->SetStyle(ui::ButtonStyle::kText);
    stop->SetCornerRadius(14);
    stop->SetEnabledTextColors(nala::kColorSystemfeedbackErrorText);
    actions_ = actions;
  }
}

AgentSpaceMenuRow::~AgentSpaceMenuRow() = default;

void AgentSpaceMenuRow::RefreshSubtitle() {
  const std::u16string text =
      refused_ ? l10n_util::GetStringUTF16(IDS_AGENT_SPACE_RESUME_REFUSED)
               : entry_.Subtitle();
  subtitle_->SetText(text);
  subtitle_->SetTooltipText(text);
  subtitle_->SetEnabledColor(
      refused_ ? ui::ColorVariant(nala::kColorSystemfeedbackErrorText)
               : ui::ColorVariant(nala::kColorTextSecondary));
}

std::u16string AgentSpaceMenuRow::GetSubtitleForTesting() const {
  return std::u16string(subtitle_->GetText());
}

bool AgentSpaceMenuRow::OnMousePressed(const ui::MouseEvent& event) {
  if (!event.IsOnlyLeftMouseButton()) {
    return false;
  }
  if (AgentSpacesModel::Activate(entry_, from_) && on_opened_) {
    on_opened_.Run();
  }
  return true;
}

void AgentSpaceMenuRow::OnMouseEntered(const ui::MouseEvent& event) {
  SetBackground(views::CreateRoundedRectBackground(
      nala::kColorContainerHighlight, kRowRadius));
}

void AgentSpaceMenuRow::OnMouseExited(const ui::MouseEvent& event) {
  // A space waiting for the user stays tinted: it is the row to look at.
  SetBackground(
      entry_.NeedsAttention()
          ? views::CreateRoundedRectBackground(
                nala::kColorSystemfeedbackWarningBackground, kRowRadius)
          : nullptr);
}

ui::Cursor AgentSpaceMenuRow::GetCursor(const ui::MouseEvent& event) {
  return ui::Cursor(ui::mojom::CursorType::kHand);
}

void AgentSpaceMenuRow::ShowContextMenuForViewImpl(
    views::View* source,
    const gfx::Point& point,
    ui::mojom::MenuSourceType source_type) {
  context_menu_ =
      std::make_unique<AgentSpaceContextMenu>(entry_, from_, on_opened_);
  context_menu_->Run(source, point, source_type);
}

void AgentSpaceMenuRow::OnControl() {
  using SpaceState = ai_chat::ExternalAgentTaskRegistry::SpaceState;
  if (entry_.space.state == SpaceState::kAgentControl) {
    AgentSpacesModel::Pause(entry_);
  } else if (entry_.space.state == SpaceState::kUserControl &&
             !AgentSpacesModel::Resume(entry_)) {
    refused_ = true;
    RefreshSubtitle();
    refusal_timer_.Start(FROM_HERE, kRefusalDuration,
                         base::BindOnce(&AgentSpaceMenuRow::ClearRefusal,
                                        weak_factory_.GetWeakPtr()));
  }
}

void AgentSpaceMenuRow::OnStop() {
  AgentSpacesModel::Stop(entry_);
}

void AgentSpaceMenuRow::ClearRefusal() {
  refused_ = false;
  RefreshSubtitle();
}

}  // namespace workspaces
#endif  // BUILDFLAG(ENABLE_BRAVE_AI_CHAT_AGENT_PROFILE)
