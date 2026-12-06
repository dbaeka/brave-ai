/* Copyright (c) 2026 The Brave Authors. All rights reserved.
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this file,
 * You can obtain one at https://mozilla.org/MPL/2.0/. */

#include "brave/browser/ui/views/workspaces/agent_space_card_view.h"

#if BUILDFLAG(ENABLE_BRAVE_AI_CHAT_AGENT_PROFILE)
#include <algorithm>
#include <utility>

#include "base/functional/bind.h"
#include "base/strings/strcat.h"
#include "base/strings/utf_string_conversions.h"
#include "brave/browser/ui/views/workspaces/agent_space_dialogs.h"
#include "brave/components/vector_icons/vector_icons.h"
#include "brave/ui/color/nala/nala_color_id.h"
#include "components/grit/brave_components_strings.h"
#include "ui/base/cursor/cursor.h"
#include "ui/base/cursor/mojom/cursor_type.mojom.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/models/image_model.h"
#include "ui/compositor/layer.h"
#include "ui/events/event.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/gfx/font.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rounded_corners_f.h"
#include "ui/gfx/image/image_skia_operations.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/background.h"
#include "ui/views/border.h"
#include "ui/views/controls/button/image_button.h"
#include "ui/views/controls/button/image_button_factory.h"
#include "ui/views/controls/button/md_text_button.h"
#include "ui/views/controls/focus_ring.h"
#include "ui/views/controls/highlight_path_generator.h"
#include "ui/views/controls/image_view.h"
#include "ui/views/controls/label.h"
#include "ui/views/layout/flex_layout_view.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/view_utils.h"

namespace workspaces {
namespace {

constexpr int kCardRadius = 14;
constexpr int kThumbnailRadius = 10;
constexpr int kPadding = 10;
constexpr int kTitleGap = 10;
constexpr int kTitleRowHeight = 22;
constexpr int kSubtitleGap = 2;
constexpr int kSubtitleHeight = 18;
constexpr int kStatusDotSize = 8;
constexpr int kPinIconSize = 14;
constexpr int kControlsMargin = 10;
constexpr int kCloseButtonSize = 28;
// Frame aspect ratio 16:10.
constexpr int kAspectWidth = 16;
constexpr int kAspectHeight = 10;
constexpr int kPreviewWidthPx = 640;
constexpr base::TimeDelta kRefusalDuration = base::Seconds(5);

}  // namespace

// The preview area of a card: a rounded frame with the live image, a
// placeholder until the first image arrives, and the hover controls on top.
class AgentSpaceThumbnail : public views::View {
  METADATA_HEADER(AgentSpaceThumbnail, views::View)

 public:
  AgentSpaceThumbnail() {
    SetBackground(views::CreateRoundedRectBackground(
        nala::kColorContainerHighlight, kThumbnailRadius));

    placeholder_ = AddChildView(std::make_unique<views::Label>());
    placeholder_->SetSubpixelRenderingEnabled(false);
    placeholder_->SetEnabledColor(nala::kColorTextTertiary);
    placeholder_->SetHorizontalAlignment(gfx::ALIGN_CENTER);
    placeholder_->SetElideBehavior(gfx::ELIDE_TAIL);
    placeholder_->SetFontList(placeholder_->font_list().DeriveWithSizeDelta(1));

    image_ = AddChildView(std::make_unique<views::ImageView>());
    image_->SetPaintToLayer();
    image_->layer()->SetFillsBoundsOpaquely(false);
    image_->layer()->SetRoundedCornerRadius(
        gfx::RoundedCornersF(kThumbnailRadius));
    image_->SetVisible(false);

    // Own layer, after the image's, so the controls paint above it.
    auto controls = std::make_unique<views::FlexLayoutView>();
    controls->SetOrientation(views::LayoutOrientation::kHorizontal);
    controls->SetCrossAxisAlignment(views::LayoutAlignment::kCenter);
    controls->SetInteriorMargin(gfx::Insets::TLBR(4, 6, 4, 6));
    controls->SetDefault(views::kMarginsKey, gfx::Insets::VH(0, 2));
    controls->SetBackground(views::CreateRoundedRectBackground(
        nala::kColorContainerBackground, 20));
    controls->SetPaintToLayer();
    controls->layer()->SetFillsBoundsOpaquely(false);
    controls->SetVisible(false);
    controls_ = AddChildView(std::move(controls));
  }

  views::View* controls() const { return controls_; }
  views::View* close_button() const { return close_button_; }

  // The close button sits in the top corner, above the image, and appears with
  // the controls.
  views::View* SetCloseButton(std::unique_ptr<views::View> button) {
    button->SetPaintToLayer();
    button->layer()->SetFillsBoundsOpaquely(false);
    button->SetVisible(false);
    close_button_ = AddChildView(std::move(button));
    return close_button_;
  }

  void SetPlaceholder(const std::u16string& text) {
    placeholder_->SetText(text);
  }

  void SetImage(const gfx::ImageSkia& image) {
    source_image_ = image;
    UpdateImage();
  }

  // views::View:
  gfx::Size CalculatePreferredSize(
      const views::SizeBounds& available_size) const override {
    const int width = available_size.width().value_or(320);
    return gfx::Size(width, width * kAspectHeight / kAspectWidth);
  }

  void Layout(PassKey) override {
    const gfx::Rect bounds = GetLocalBounds();
    image_->SetBoundsRect(bounds);
    UpdateImage();
    const int label_height = placeholder_->GetPreferredSize().height();
    placeholder_->SetBounds(12, (bounds.height() - label_height) / 2,
                            std::max(0, bounds.width() - 24), label_height);
    const gfx::Size controls_size =
        controls_->GetPreferredSize(views::SizeBounds(
            std::max(0, bounds.width() - 2 * kControlsMargin), {}));
    controls_->SetBoundsRect(gfx::Rect(
        gfx::Point((bounds.width() - controls_size.width()) / 2,
                   bounds.height() - controls_size.height() - kControlsMargin),
        controls_size));
    if (close_button_) {
      const gfx::Size close_size = close_button_->GetPreferredSize();
      close_button_->SetBoundsRect(gfx::Rect(
          gfx::Point(bounds.right() - close_size.width() - kControlsMargin,
                     kControlsMargin),
          close_size));
    }
  }

 private:
  // Fills the frame without distorting the page: the top of the page, cropped
  // to the frame's aspect ratio.
  void UpdateImage() {
    if (source_image_.isNull() || width() <= 0 || height() <= 0) {
      return;
    }
    const gfx::Size source = source_image_.size();
    gfx::Rect crop(source);
    const int64_t wanted_height =
        static_cast<int64_t>(source.width()) * height() / width();
    if (wanted_height <= source.height()) {
      crop.set_height(static_cast<int>(std::max<int64_t>(1, wanted_height)));
    } else {
      const int64_t wanted_width =
          static_cast<int64_t>(source.height()) * width() / height();
      crop.set_width(static_cast<int>(std::max<int64_t>(1, wanted_width)));
      crop.set_x((source.width() - crop.width()) / 2);
    }
    image_->SetImage(ui::ImageModel::FromImageSkia(
        gfx::ImageSkiaOperations::ExtractSubset(source_image_, crop)));
    image_->SetImageSize(size());
    image_->SetVisible(true);
    placeholder_->SetVisible(false);
  }

  raw_ptr<views::Label> placeholder_ = nullptr;
  raw_ptr<views::ImageView> image_ = nullptr;
  raw_ptr<views::View> controls_ = nullptr;
  raw_ptr<views::View> close_button_ = nullptr;
  gfx::ImageSkia source_image_;
};

BEGIN_METADATA(AgentSpaceThumbnail)
END_METADATA

BEGIN_METADATA(AgentSpaceCardView)
END_METADATA

AgentSpaceCardView::AgentSpaceCardView(Entry entry,
                                       BrowserWindowInterface* from,
                                       ActivateCallback on_activate,
                                       base::RepeatingClosure on_opened)
    : entry_(std::move(entry)),
      from_(from),
      on_activate_(std::move(on_activate)),
      on_opened_(std::move(on_opened)) {
  set_context_menu_controller(this);
  // Hover is the whole card, buttons included: without this, moving onto the
  // close button or the controls counts as leaving the card, and they vanish
  // under the pointer.
  SetNotifyEnterExitOnChild(true);
  SetFocusBehavior(FocusBehavior::ALWAYS);
  SetAccessibleRole(ax::mojom::Role::kButton);
  views::InstallRoundRectHighlightPathGenerator(this, gfx::Insets(),
                                                kCardRadius);
  Rebuild();
  // After the content: the ring is a child that has no size of its own.
  views::FocusRing::Install(this);
}

AgentSpaceCardView::~AgentSpaceCardView() = default;

void AgentSpaceCardView::Rebuild() {
  thumbnail_ = AddChildView(std::make_unique<AgentSpaceThumbnail>());

  auto* control_button = thumbnail_->controls()->AddChildView(
      std::make_unique<views::MdTextButton>(
          base::BindRepeating(&AgentSpaceCardView::OnControl,
                              base::Unretained(this)),
          std::u16string()));
  control_button->SetStyle(ui::ButtonStyle::kTonal);
  control_button->SetCornerRadius(16);
  auto* stop_button = thumbnail_->controls()->AddChildView(
      std::make_unique<views::MdTextButton>(
          base::BindRepeating(&AgentSpaceCardView::OnStop,
                              base::Unretained(this)),
          l10n_util::GetStringUTF16(IDS_AGENT_SPACE_STOP_BUTTON)));
  stop_button->SetStyle(ui::ButtonStyle::kText);
  stop_button->SetCornerRadius(16);
  stop_button->SetEnabledTextColors(nala::kColorSystemfeedbackErrorText);

  auto close = views::CreateVectorImageButton(base::BindRepeating(
      &AgentSpaceCardView::OnClose, base::Unretained(this)));
  views::SetImageFromVectorIconWithColor(
      close.get(), kLeoCloseIcon, 14,
      views::IconColors(nala::kColorIconDefault, nala::kColorIconDisabled));
  close->SetTooltipText(l10n_util::GetStringUTF16(IDS_AGENT_SPACE_MENU_CLOSE));
  close->GetViewAccessibility().SetName(
      l10n_util::GetStringUTF16(IDS_AGENT_SPACE_MENU_CLOSE));
  close->SetBackground(views::CreateRoundedRectBackground(
      nala::kColorContainerBackground, kCloseButtonSize / 2));
  views::InstallCircleHighlightPathGenerator(close.get());
  close->SetPreferredSize(gfx::Size(kCloseButtonSize, kCloseButtonSize));
  thumbnail_->SetCloseButton(std::move(close));

  auto title_row = std::make_unique<views::FlexLayoutView>();
  title_row->SetOrientation(views::LayoutOrientation::kHorizontal);
  title_row->SetCrossAxisAlignment(views::LayoutAlignment::kCenter);
  status_dot_ = title_row->AddChildView(std::make_unique<views::View>());
  status_dot_->SetPreferredSize(gfx::Size(kStatusDotSize, kStatusDotSize));
  status_dot_->SetProperty(views::kMarginsKey, gfx::Insets::TLBR(0, 0, 0, 8));
  name_label_ = title_row->AddChildView(std::make_unique<views::Label>());
  name_label_->SetSubpixelRenderingEnabled(false);
  name_label_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
  name_label_->SetEnabledColor(nala::kColorTextPrimary);
  name_label_->SetElideBehavior(gfx::ELIDE_TAIL);
  name_label_->SetFontList(
      name_label_->font_list().DeriveWithSizeDelta(1).DeriveWithWeight(
          gfx::Font::Weight::SEMIBOLD));
  name_label_->SetProperty(
      views::kFlexBehaviorKey,
      views::FlexSpecification(views::MinimumFlexSizeRule::kScaleToZero,
                               views::MaximumFlexSizeRule::kUnbounded));
  pin_icon_ = title_row->AddChildView(std::make_unique<views::ImageView>());
  pin_icon_->SetImage(ui::ImageModel::FromVectorIcon(
      kLeoPinIcon, nala::kColorIconDefault, kPinIconSize));
  pin_icon_->SetTooltipText(l10n_util::GetStringUTF16(IDS_AGENT_SPACE_PINNED));
  pin_icon_->SetProperty(views::kMarginsKey, gfx::Insets::TLBR(0, 6, 0, 0));
  title_row_ = AddChildView(std::move(title_row));

  subtitle_label_ = AddChildView(std::make_unique<views::Label>());
  subtitle_label_->SetSubpixelRenderingEnabled(false);
  subtitle_label_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
  subtitle_label_->SetElideBehavior(gfx::ELIDE_TAIL);
  subtitle_label_->SetFontList(
      subtitle_label_->font_list().DeriveWithSizeDelta(-1));

  SetBackground(views::CreateRoundedRectBackground(
      nala::kColorContainerBackground, kCardRadius));
  SetBorder(views::CreateRoundedRectBorder(1, kCardRadius,
                                           nala::kColorDividerSubtle));
  RefreshText();
  UpdateControlsVisibility();
}

void AgentSpaceCardView::RefreshText() {
  using SpaceState = ai_chat::ExternalAgentTaskRegistry::SpaceState;
  const auto& space = entry_.space;
  const bool user_action = space.state == SpaceState::kUserControl;

  name_label_->SetText(space.name);
  name_label_->SetTooltipText(space.name);
  pin_icon_->SetVisible(space.pinned);

  // A refused "Return to agent" replaces the status for a few seconds.
  const std::u16string subtitle =
      refused_ ? l10n_util::GetStringUTF16(IDS_AGENT_SPACE_RESUME_REFUSED)
               : entry_.Subtitle();
  subtitle_label_->SetText(subtitle);
  subtitle_label_->SetTooltipText(subtitle);
  subtitle_label_->SetEnabledColor(
      refused_ ? ui::ColorVariant(nala::kColorSystemfeedbackErrorText)
               : ui::ColorVariant(nala::kColorTextSecondary));
  SetAccessibleName(base::StrCat({space.name, u", ", subtitle}));

  const bool stopped = space.state == SpaceState::kUserOwned;
  status_dot_->SetBackground(views::CreateRoundedRectBackground(
      entry_.StatusColor(), kStatusDotSize / 2));

  thumbnail_->SetPlaceholder(base::UTF8ToUTF16(space.origin.host()));

  auto* control_button = views::AsViewClass<views::MdTextButton>(
      thumbnail_->controls()->children()[0]);
  control_button->SetText(l10n_util::GetStringUTF16(
      user_action ? IDS_AGENT_SPACE_RETURN_BUTTON
                  : IDS_AGENT_SPACE_TAKE_OVER_BUTTON));
  // A stopped space has nothing left to control.
  thumbnail_->controls()->SetEnabled(!stopped);

  const bool controllable = !stopped;
  for (views::View* child : thumbnail_->controls()->children()) {
    child->SetVisible(controllable);
  }
  UpdateControlsVisibility();
  InvalidateLayout();
}

void AgentSpaceCardView::Update(Entry entry) {
  const tabs::TabHandle old_tab =
      entry_.space.tabs.empty() ? tabs::TabHandle() : entry_.space.tabs.front();
  entry_ = std::move(entry);
  const tabs::TabHandle new_tab =
      entry_.space.tabs.empty() ? tabs::TabHandle() : entry_.space.tabs.front();
  RefreshText();
  UpdatePreview(/*restart=*/old_tab != new_tab);
}

bool AgentSpaceCardView::GetNeedsNotificationWhenVisibleBoundsChange() const {
  return true;
}

void AgentSpaceCardView::OnVisibleBoundsChanged() {
  UpdatePreview(/*restart=*/false);
}

void AgentSpaceCardView::UpdatePreview(bool restart) {
  if (!GetWidget()) {
    return;
  }
  // A card scrolled out of the overview keeps no live preview: with many
  // spaces, every page would otherwise keep being captured. Before the first
  // layout there is nothing to compare, so it counts as visible.
  const bool visible = size().IsEmpty() || !GetVisibleBounds().IsEmpty();
  if (!visible) {
    preview_.reset();
    return;
  }
  if (!preview_ || restart) {
    StartPreview();
  }
}

std::u16string AgentSpaceCardView::GetSubtitleForTesting() const {
  return std::u16string(subtitle_label_->GetText());
}

views::View* AgentSpaceCardView::GetControlsForTesting() const {
  return thumbnail_->controls();
}

views::View* AgentSpaceCardView::GetCloseButtonForTesting() const {
  return thumbnail_->close_button();
}

int AgentSpaceCardView::CalculateHeightForWidth(int width) const {
  const gfx::Insets border = GetInsets();
  const int inner = std::max(0, width - border.width() - 2 * kPadding);
  return border.height() + 2 * kPadding + inner * kAspectHeight / kAspectWidth +
         kTitleGap + kTitleRowHeight + kSubtitleGap + kSubtitleHeight;
}

gfx::Size AgentSpaceCardView::CalculatePreferredSize(
    const views::SizeBounds& available_size) const {
  const int width = available_size.width().value_or(320);
  return gfx::Size(width, CalculateHeightForWidth(width));
}

void AgentSpaceCardView::Layout(PassKey) {
  const gfx::Rect bounds = GetContentsBounds();
  const int inner_width = std::max(0, bounds.width() - 2 * kPadding);
  const int thumbnail_height = inner_width * kAspectHeight / kAspectWidth;
  int y = bounds.y() + kPadding;
  thumbnail_->SetBounds(bounds.x() + kPadding, y, inner_width,
                        thumbnail_height);
  y += thumbnail_height + kTitleGap;
  title_row_->SetBounds(bounds.x() + kPadding, y, inner_width, kTitleRowHeight);
  y += kTitleRowHeight + kSubtitleGap;
  subtitle_label_->SetBounds(bounds.x() + kPadding + 2, y,
                             std::max(0, inner_width - 2), kSubtitleHeight);
}

bool AgentSpaceCardView::OnMousePressed(const ui::MouseEvent& event) {
  if (!event.IsOnlyLeftMouseButton()) {
    return false;
  }
  RequestFocus();
  on_activate_.Run(entry_);
  return true;
}

bool AgentSpaceCardView::OnKeyPressed(const ui::KeyEvent& event) {
  if (event.key_code() == ui::VKEY_RETURN ||
      event.key_code() == ui::VKEY_SPACE) {
    on_activate_.Run(entry_);
    return true;
  }
  return false;
}

ui::Cursor AgentSpaceCardView::GetCursor(const ui::MouseEvent& event) {
  return ui::Cursor(ui::mojom::CursorType::kHand);
}

void AgentSpaceCardView::ShowContextMenuForViewImpl(
    views::View* source,
    const gfx::Point& point,
    ui::mojom::MenuSourceType source_type) {
  context_menu_ = CreateContextMenuForTesting();
  context_menu_->Run(source, point, source_type);
}

std::unique_ptr<AgentSpaceContextMenu>
AgentSpaceCardView::CreateContextMenuForTesting() const {
  return std::make_unique<AgentSpaceContextMenu>(entry_, from_, on_opened_);
}

void AgentSpaceCardView::OnMouseEntered(const ui::MouseEvent& event) {
  SetHovered(true);
}

void AgentSpaceCardView::OnMouseExited(const ui::MouseEvent& event) {
  SetHovered(false);
}

void AgentSpaceCardView::OnFocus() {
  views::View::OnFocus();
  UpdateControlsVisibility();
}

void AgentSpaceCardView::OnBlur() {
  views::View::OnBlur();
  UpdateControlsVisibility();
}

void AgentSpaceCardView::SetHovered(bool hovered) {
  if (hovered_ == hovered) {
    return;
  }
  hovered_ = hovered;
  UpdateControlsVisibility();
}

void AgentSpaceCardView::UpdateControlsVisibility() {
  if (!thumbnail_) {
    return;
  }
  // Shown on hover, and while the card or one of its buttons has focus so the
  // controls stay reachable from the keyboard.
  const views::FocusManager* focus_manager = GetFocusManager();
  const views::View* focused =
      focus_manager ? focus_manager->GetFocusedView() : nullptr;
  const bool focus_within = focused && Contains(focused);
  const bool controllable =
      entry_.space.state !=
      ai_chat::ExternalAgentTaskRegistry::SpaceState::kUserOwned;
  // A space waiting for the user keeps its controls up: "Return to agent" is
  // what they came for, and it must not wait for a hover.
  const bool waiting = entry_.NeedsAttention();
  thumbnail_->controls()->SetVisible(controllable &&
                                     (hovered_ || focus_within || waiting));
  // Any space can be closed, including one the agent has left.
  thumbnail_->close_button()->SetVisible(hovered_ || focus_within);
  // The border lights up on hover, so the card reads as clickable, and stays
  // warm while the card needs the user.
  SetBorder(views::CreateRoundedRectBorder(
      1, kCardRadius,
      waiting    ? ui::ColorVariant(nala::kColorSystemfeedbackWarningIcon)
      : hovered_ ? ui::ColorVariant(nala::kColorDividerStrong)
                 : ui::ColorVariant(nala::kColorDividerSubtle)));
}

void AgentSpaceCardView::AddedToWidget() {
  views::View::AddedToWidget();
  UpdatePreview(/*restart=*/true);
}

void AgentSpaceCardView::RemovedFromWidget() {
  preview_.reset();
  views::View::RemovedFromWidget();
}

void AgentSpaceCardView::StartPreview() {
  preview_.reset();
  if (entry_.space.tabs.empty()) {
    return;
  }
  preview_ = std::make_unique<AgentSpacePreview>(
      entry_.space.tabs.front(), kPreviewWidthPx,
      base::BindRepeating(&AgentSpaceCardView::OnPreviewImage,
                          weak_factory_.GetWeakPtr()));
}

void AgentSpaceCardView::OnPreviewImage(const gfx::ImageSkia& image) {
  preview_image_ = image;
  thumbnail_->SetImage(image);
}

void AgentSpaceCardView::OnControl() {
  using SpaceState = ai_chat::ExternalAgentTaskRegistry::SpaceState;
  if (entry_.space.state == SpaceState::kAgentControl) {
    AgentSpacesModel::Pause(entry_);
    return;
  }
  if (entry_.space.state == SpaceState::kUserControl &&
      !AgentSpacesModel::Resume(entry_)) {
    // The task can no longer be resumed: say so, briefly.
    refused_ = true;
    RefreshText();
    refusal_timer_.Start(FROM_HERE, kRefusalDuration,
                         base::BindOnce(&AgentSpaceCardView::ClearRefusal,
                                        weak_factory_.GetWeakPtr()));
  }
}

void AgentSpaceCardView::OnStop() {
  AgentSpacesModel::Stop(entry_);
}

void AgentSpaceCardView::OnClose() {
  CloseAgentSpaceAskingFirst(entry_, from_);
}

void AgentSpaceCardView::ClearRefusal() {
  refused_ = false;
  RefreshText();
}

}  // namespace workspaces
#endif  // BUILDFLAG(ENABLE_BRAVE_AI_CHAT_AGENT_PROFILE)
