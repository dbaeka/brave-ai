/* Copyright (c) 2026 The Brave Authors. All rights reserved.
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this file,
 * You can obtain one at https://mozilla.org/MPL/2.0/. */

#include "brave/browser/ui/views/workspaces/agent_spaces_pane.h"

#if BUILDFLAG(ENABLE_BRAVE_AI_CHAT_AGENT_PROFILE)
#include <algorithm>
#include <map>
#include <set>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/ptr_util.h"
#include "base/no_destructor.h"
#include "base/task/sequenced_task_runner.h"
#include "brave/browser/ui/views/workspaces/agent_access_menu.h"
#include "brave/browser/ui/views/workspaces/agent_new_space_menu.h"
#include "brave/browser/ui/views/workspaces/agent_space_card_view.h"
#include "brave/components/vector_icons/vector_icons.h"
#include "brave/ui/color/nala/nala_color_id.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "components/grit/brave_components_strings.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/models/image_model.h"
#include "ui/base/ui_base_types.h"
#include "ui/compositor/layer.h"
#include "ui/events/event.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/gfx/font.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/views/background.h"
#include "ui/views/border.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/controls/button/image_button.h"
#include "ui/views/controls/button/image_button_factory.h"
#include "ui/views/controls/button/md_text_button.h"
#include "ui/views/controls/focus_ring.h"
#include "ui/views/controls/highlight_path_generator.h"
#include "ui/views/controls/image_view.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/scroll_view.h"
#include "ui/views/layout/flex_layout.h"
#include "ui/views/layout/flex_layout_view.h"
#include "ui/views/view_class_properties.h"

namespace workspaces {
namespace {

constexpr int kMargin = 24;
constexpr int kGap = 16;
constexpr int kMinCardWidth = 280;
constexpr int kMaxColumns = 4;
constexpr int kSectionHeaderHeight = 22;
constexpr int kSectionHeaderGap = 10;
constexpr int kSectionGap = 24;
constexpr int kEmptyIconSize = 40;
constexpr int kEmptyMaxTextWidth = 380;

// One pane per browser view.
std::map<const views::View*, AgentSpacesPane*>& OpenPanes() {
  static base::NoDestructor<std::map<const views::View*, AgentSpacesPane*>>
      panes;
  return *panes;
}

using Key = std::pair<base::FilePath, int>;

Key KeyOf(const AgentSpacesModel::Entry& entry) {
  return {entry.profile_path, entry.space.id.value()};
}

views::Label* AddChip(views::View* parent,
                      ui::ColorVariant background,
                      ui::ColorVariant text) {
  auto* chip = parent->AddChildView(std::make_unique<views::Label>());
  chip->SetSubpixelRenderingEnabled(false);
  chip->SetEnabledColor(text);
  chip->SetBackground(views::CreateRoundedRectBackground(background, 12));
  chip->SetBorder(views::CreateEmptyBorder(gfx::Insets::VH(3, 10)));
  chip->SetFontList(chip->font_list().DeriveWithSizeDelta(-1).DeriveWithWeight(
      gfx::Font::Weight::MEDIUM));
  chip->SetProperty(views::kMarginsKey, gfx::Insets::TLBR(0, 10, 0, 0));
  return chip;
}

constexpr int kPlusCardRadius = 14;
constexpr int kPlusIconSize = 28;

}  // namespace

// The last cell of the grid: the "+" of Ego's overview, which makes a space of
// the user's own.
class NewSpaceCard : public views::Button {
  METADATA_HEADER(NewSpaceCard, views::Button)

 public:
  explicit NewSpaceCard(PressedCallback callback)
      : views::Button(std::move(callback)) {
    auto* layout = SetLayoutManager(std::make_unique<views::FlexLayout>());
    layout->SetOrientation(views::LayoutOrientation::kVertical)
        .SetMainAxisAlignment(views::LayoutAlignment::kCenter)
        .SetCrossAxisAlignment(views::LayoutAlignment::kCenter);
    auto* icon = AddChildView(std::make_unique<views::ImageView>());
    icon->SetImage(ui::ImageModel::FromVectorIcon(
        kLeoPlusAddIcon, nala::kColorIconDefault, kPlusIconSize));
    icon->SetCanProcessEventsWithinSubtree(false);
    auto* label = AddChildView(std::make_unique<views::Label>(
        l10n_util::GetStringUTF16(IDS_AGENT_NEW_SPACE_CARD)));
    label->SetSubpixelRenderingEnabled(false);
    label->SetEnabledColor(nala::kColorTextSecondary);
    label->SetProperty(views::kMarginsKey, gfx::Insets::TLBR(8, 0, 0, 0));
    label->SetCanProcessEventsWithinSubtree(false);
    SetAccessibleName(l10n_util::GetStringUTF16(IDS_AGENT_NEW_SPACE_CARD));
    SetFocusBehavior(FocusBehavior::ALWAYS);
    views::InstallRoundRectHighlightPathGenerator(this, gfx::Insets(),
                                                  kPlusCardRadius);
    views::FocusRing::Install(this);
    UpdateLook();
  }

  // views::Button:
  void StateChanged(ButtonState old_state) override { UpdateLook(); }

 private:
  void UpdateLook() {
    const bool hot = GetState() == STATE_HOVERED || GetState() == STATE_PRESSED;
    SetBackground(views::CreateRoundedRectBackground(
        hot ? nala::kColorContainerBackground : nala::kColorContainerHighlight,
        kPlusCardRadius));
    SetBorder(views::CreateRoundedRectBorder(
        1, kPlusCardRadius,
        hot ? nala::kColorDividerStrong : nala::kColorDividerSubtle));
  }
};

BEGIN_METADATA(NewSpaceCard)
END_METADATA

// The scrolling body: sections of cards laid out as a grid whose column count
// follows the width. Cards are kept across updates (matched by profile and
// task) so their previews do not flash.
class AgentSpacesContent : public views::View {
  METADATA_HEADER(AgentSpacesContent, views::View)

 public:
  // `on_new_space` is given the view to anchor a menu to.
  AgentSpacesContent(BrowserWindowInterface* browser,
                     AgentSpaceCardView::ActivateCallback on_activate,
                     base::RepeatingClosure on_opened,
                     base::RepeatingCallback<void(views::View*)> on_new_space)
      : browser_(browser),
        on_activate_(std::move(on_activate)),
        on_opened_(std::move(on_opened)),
        on_new_space_(std::move(on_new_space)) {
    SetBackground(views::CreateSolidBackground(nala::kColorContainerHighlight));
    plus_ = AddChildView(std::make_unique<NewSpaceCard>(
        views::Button::PressedCallback(base::BindRepeating(
            &AgentSpacesContent::OnPlusPressed, base::Unretained(this)))));
    plus_->SetVisible(false);
  }

  NewSpaceCard* plus_card() const { return plus_; }

  void Sync(const std::vector<AgentSpacesModel::Entry>& entries) {
    std::set<base::FilePath> profiles;
    for (const auto& entry : entries) {
      profiles.insert(entry.profile_path);
    }
    const bool show_section_headers = profiles.size() > 1;

    // Drop every pointer to old headers first, then the headers themselves.
    std::vector<raw_ptr<views::Label>> old_headers;
    for (auto& section : sections_) {
      if (section.header) {
        old_headers.push_back(section.header);
      }
    }
    sections_.clear();
    for (views::Label* header : old_headers) {
      RemoveChildViewT(header);
    }

    std::map<Key, raw_ptr<AgentSpaceCardView>> kept;
    for (const auto& entry : entries) {
      const Key key = KeyOf(entry);
      AgentSpaceCardView* card = nullptr;
      if (auto it = cards_.find(key); it != cards_.end()) {
        card = it->second;
        card->Update(entry);
      } else {
        card = AddChildView(std::make_unique<AgentSpaceCardView>(
            entry, browser_, on_activate_, on_opened_));
      }
      kept[key] = card;
      if (sections_.empty() ||
          sections_.back().profile_path != entry.profile_path) {
        Section section;
        section.profile_path = entry.profile_path;
        if (show_section_headers) {
          auto* header = AddChildView(std::make_unique<views::Label>());
          // The scroll view paints its content on a layer of its own, which
          // is not opaque: subpixel text would trip Chromium's check.
          header->SetSubpixelRenderingEnabled(false);
          header->SetText(entry.ProfileLabel());
          header->SetHorizontalAlignment(gfx::ALIGN_LEFT);
          header->SetEnabledColor(nala::kColorTextSecondary);
          header->SetFontList(header->font_list().DeriveWithWeight(
              gfx::Font::Weight::SEMIBOLD));
          section.header = header;
        }
        sections_.push_back(std::move(section));
      }
      sections_.back().cards.push_back(card);
    }

    std::vector<AgentSpaceCardView*> removed;
    for (auto& [key, card] : cards_) {
      if (!kept.contains(key)) {
        removed.push_back(card);
      }
    }
    cards_ = std::move(kept);
    for (AgentSpaceCardView* card : removed) {
      RemoveChildViewT(card);
    }
    // The "+" is the last cell, and the last in the tab order.
    plus_->SetVisible(!sections_.empty());
    ReorderChildView(plus_, children().size() - 1);
    InvalidateLayout();
  }

  // The height the content needs at `width`. Also fixes the column count.
  int HeightForWidth(int width) { return Arrange(width, /*apply=*/false); }

  int columns() const { return columns_; }
  size_t card_count() const { return cards_.size(); }
  AgentSpaceCardView* card(size_t index) const {
    size_t i = 0;
    for (const auto& section : sections_) {
      for (AgentSpaceCardView* card : section.cards) {
        if (i++ == index) {
          return card;
        }
      }
    }
    return nullptr;
  }

  // views::View:
  void Layout(PassKey) override { Arrange(width(), /*apply=*/true); }

 private:
  struct Section {
    base::FilePath profile_path;
    raw_ptr<views::Label> header = nullptr;
    std::vector<raw_ptr<AgentSpaceCardView>> cards;
  };

  int Arrange(int width, bool apply) {
    columns_ = AgentSpacesPane::ColumnsForWidth(width);
    const int cell_width =
        std::max(0, (width - 2 * kMargin - (columns_ - 1) * kGap) / columns_);
    int y = 8;
    for (const auto& section : sections_) {
      if (section.header) {
        if (apply) {
          section.header->SetBounds(kMargin, y, width - 2 * kMargin,
                                    kSectionHeaderHeight);
        }
        y += kSectionHeaderHeight + kSectionHeaderGap;
      }
      const int card_height =
          section.cards.empty()
              ? 0
              : section.cards.front()->CalculateHeightForWidth(cell_width);
      // The "+" is one more cell at the end of the last section.
      const bool has_plus = &section == &sections_.back();
      const size_t cells = section.cards.size() + (has_plus ? 1 : 0);
      for (size_t i = 0; i < cells; ++i) {
        if (apply) {
          const int column = static_cast<int>(i) % columns_;
          const int row = static_cast<int>(i) / columns_;
          // Mirrored in right-to-left locales, so the grid reads the same way
          // as the text.
          views::View* cell =
              i < section.cards.size()
                  ? static_cast<views::View*>(section.cards[i].get())
                  : plus_.get();
          cell->SetBoundsRect(GetMirroredRect(gfx::Rect(
              kMargin + column * (cell_width + kGap),
              y + row * (card_height + kGap), cell_width, card_height)));
        }
      }
      const int rows = (static_cast<int>(cells) + columns_ - 1) / columns_;
      y += rows * card_height + std::max(0, rows - 1) * kGap + kSectionGap;
    }
    return std::max(0, y - kSectionGap) + kMargin;
  }

  void OnPlusPressed() { on_new_space_.Run(plus_); }

  raw_ptr<BrowserWindowInterface> browser_;
  AgentSpaceCardView::ActivateCallback on_activate_;
  base::RepeatingClosure on_opened_;
  base::RepeatingCallback<void(views::View*)> on_new_space_;
  raw_ptr<NewSpaceCard> plus_ = nullptr;
  std::vector<Section> sections_;
  std::map<Key, raw_ptr<AgentSpaceCardView>> cards_;
  int columns_ = 1;
};

BEGIN_METADATA(AgentSpacesContent)
END_METADATA

BEGIN_METADATA(AgentSpacesPane)
END_METADATA

// static
int AgentSpacesPane::ColumnsForWidth(int width) {
  return std::clamp((width - 2 * kMargin + kGap) / (kMinCardWidth + kGap), 1,
                    kMaxColumns);
}

// static
AgentSpacesPane* AgentSpacesPane::Get(BrowserWindowInterface* browser) {
  auto* browser_view = BrowserView::GetBrowserViewForBrowser(browser);
  auto it = OpenPanes().find(browser_view);
  return it == OpenPanes().end() ? nullptr : it->second;
}

// static
AgentSpacesPane* AgentSpacesPane::Show(BrowserWindowInterface* browser) {
  if (auto* open = Get(browser)) {
    open->RequestFocus();
    return open;
  }
  auto* browser_view = BrowserView::GetBrowserViewForBrowser(browser);
  if (!browser_view) {
    return nullptr;
  }
  auto pane = base::WrapUnique(new AgentSpacesPane(browser));
  pane->browser_view_ = browser_view;
  pane->contents_container_ = browser_view->contents_container();
  AgentSpacesPane* result = browser_view->AddChildView(std::move(pane));
  OpenPanes()[browser_view] = result;
  result->container_observation_.Observe(result->contents_container_);
  result->browser_view_observation_.Observe(browser_view);
  result->Build();
  result->FitToContentArea();
  result->Refresh();
  result->RequestFocus();
  return result;
}

AgentSpacesPane::AgentSpacesPane(BrowserWindowInterface* browser)
    : browser_(browser) {}

AgentSpacesPane::~AgentSpacesPane() {
  Unregister();
}

void AgentSpacesPane::Unregister() {
  // By value: the browser view may already be gone.
  std::erase_if(OpenPanes(),
                [this](const auto& item) { return item.second == this; });
}

void AgentSpacesPane::Build() {
  // A page of its own: opaque, on a layer so it sits above the web contents.
  SetPaintToLayer();
  layer()->SetFillsBoundsOpaquely(true);
  SetBackground(views::CreateSolidBackground(nala::kColorContainerHighlight));
  SetFocusBehavior(FocusBehavior::ALWAYS);
  SetAccessibleRole(ax::mojom::Role::kRegion);
  SetAccessibleName(l10n_util::GetStringUTF16(IDS_AGENT_OVERVIEW_TITLE));

  auto header = std::make_unique<views::FlexLayoutView>();
  header->SetOrientation(views::LayoutOrientation::kHorizontal);
  header->SetCrossAxisAlignment(views::LayoutAlignment::kCenter);
  header->SetInteriorMargin(gfx::Insets::TLBR(20, kMargin + 4, 12, kMargin));
  auto* title = header->AddChildView(std::make_unique<views::Label>(
      l10n_util::GetStringUTF16(IDS_AGENT_OVERVIEW_TITLE)));
  title->SetEnabledColor(nala::kColorTextPrimary);
  title->SetFontList(title->font_list().DeriveWithSizeDelta(8).DeriveWithWeight(
      gfx::Font::Weight::SEMIBOLD));
  count_chip_ = AddChip(header.get(), nala::kColorContainerBackground,
                        nala::kColorTextSecondary);
  running_chip_ = AddChip(header.get(), nala::kColorContainerBackground,
                          nala::kColorTextSecondary);
  auto* spacer = header->AddChildView(std::make_unique<views::View>());
  spacer->SetProperty(
      views::kFlexBehaviorKey,
      views::FlexSpecification(views::MinimumFlexSizeRule::kScaleToZero,
                               views::MaximumFlexSizeRule::kUnbounded));
  auto back = std::make_unique<views::MdTextButton>(
      base::BindRepeating(&AgentSpacesPane::OnBack, base::Unretained(this)),
      l10n_util::GetStringUTF16(IDS_AGENT_BACK_TO_WINDOW));
  back->SetStyle(ui::ButtonStyle::kText);
  back->SetProperty(views::kMarginsKey, gfx::Insets::TLBR(0, 0, 0, 8));
  back_button_ = header->AddChildView(std::move(back));
  auto create = std::make_unique<views::MdTextButton>(
      base::BindRepeating(&AgentSpacesPane::OnNewSpace, base::Unretained(this)),
      l10n_util::GetStringUTF16(IDS_AGENT_NEW_SPACE_BUTTON));
  create->SetProperty(views::kMarginsKey, gfx::Insets::TLBR(0, 0, 0, 8));
  new_space_button_ = header->AddChildView(std::move(create));
  auto access = std::make_unique<views::MdTextButton>(
      base::BindRepeating(&AgentSpacesPane::ShowAccessMenu,
                          base::Unretained(this)),
      l10n_util::GetStringUTF16(IDS_AGENT_ACCESS_BUTTON));
  access->SetStyle(ui::ButtonStyle::kText);
  access->SetTooltipText(l10n_util::GetStringUTF16(IDS_AGENT_ACCESS_TOOLTIP));
  access->SetProperty(views::kMarginsKey, gfx::Insets::TLBR(0, 0, 0, 8));
  access_button_ = header->AddChildView(std::move(access));
  auto close = views::CreateVectorImageButton(
      base::BindRepeating(&AgentSpacesPane::Close, base::Unretained(this)));
  views::SetImageFromVectorIconWithColor(
      close.get(), kLeoCloseIcon, 20,
      views::IconColors(nala::kColorIconDefault, nala::kColorIconDisabled));
  close->SetTooltipText(l10n_util::GetStringUTF16(IDS_AGENT_OVERVIEW_CLOSE));
  close->GetViewAccessibility().SetName(
      l10n_util::GetStringUTF16(IDS_AGENT_OVERVIEW_CLOSE));
  views::InstallCircleHighlightPathGenerator(close.get());
  close->SetPreferredSize(gfx::Size(32, 32));
  close_button_ = header->AddChildView(std::move(close));
  // In a narrow pane the header gives way, least important first: the counts,
  // then Back, Access and New space. The title elides last; the close button
  // never leaves.
  const auto snaps = [](int order) {
    return views::FlexSpecification(
               views::MinimumFlexSizeRule::kPreferredSnapToZero,
               views::MaximumFlexSizeRule::kPreferred)
        .WithOrder(order);
  };
  title->SetElideBehavior(gfx::ELIDE_TAIL);
  title->SetProperty(
      views::kFlexBehaviorKey,
      views::FlexSpecification(views::MinimumFlexSizeRule::kScaleToZero,
                               views::MaximumFlexSizeRule::kPreferred)
          .WithOrder(1));
  new_space_button_->SetProperty(views::kFlexBehaviorKey, snaps(2));
  back_button_->SetProperty(views::kFlexBehaviorKey, snaps(3));
  access_button_->SetProperty(views::kFlexBehaviorKey, snaps(4));
  count_chip_->SetProperty(views::kFlexBehaviorKey, snaps(5));
  running_chip_->SetProperty(views::kFlexBehaviorKey, snaps(6));
  header_ = AddChildView(std::move(header));

  // What a space is, said once where the user decides: it cannot see their
  // own browsing.
  note_ = AddChildView(std::make_unique<views::Label>(
      l10n_util::GetStringUTF16(IDS_AGENT_OVERVIEW_NOTE)));
  note_->SetSubpixelRenderingEnabled(false);
  note_->SetMultiLine(true);
  note_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
  note_->SetEnabledColor(nala::kColorTextSecondary);

  auto scroll = std::make_unique<views::ScrollView>();
  scroll->SetBackgroundColor(std::nullopt);
  scroll->SetDrawOverflowIndicator(false);
  scroll->SetHorizontalScrollBarMode(
      views::ScrollView::ScrollBarMode::kDisabled);
  content_ = scroll->SetContents(std::make_unique<AgentSpacesContent>(
      browser_,
      base::BindRepeating(&AgentSpacesPane::OnActivate, base::Unretained(this)),
      base::BindRepeating(&AgentSpacesPane::Close, base::Unretained(this)),
      base::BindRepeating(&AgentSpacesPane::StartNewSpace,
                          base::Unretained(this))));
  scroll_ = AddChildView(std::move(scroll));

  auto empty = std::make_unique<views::FlexLayoutView>();
  empty->SetOrientation(views::LayoutOrientation::kVertical);
  empty->SetMainAxisAlignment(views::LayoutAlignment::kCenter);
  empty->SetCrossAxisAlignment(views::LayoutAlignment::kCenter);
  auto* icon = empty->AddChildView(std::make_unique<views::ImageView>());
  icon->SetImage(ui::ImageModel::FromVectorIcon(
      kLeoSpacesIcon, nala::kColorIconDefault, kEmptyIconSize));
  icon->SetProperty(views::kMarginsKey, gfx::Insets::TLBR(0, 0, 12, 0));
  auto* empty_title = empty->AddChildView(std::make_unique<views::Label>(
      l10n_util::GetStringUTF16(IDS_AGENT_SPACES_EMPTY_TITLE)));
  empty_title->SetEnabledColor(nala::kColorTextPrimary);
  empty_title->SetFontList(
      empty_title->font_list().DeriveWithSizeDelta(3).DeriveWithWeight(
          gfx::Font::Weight::SEMIBOLD));
  auto* empty_body = empty->AddChildView(std::make_unique<views::Label>(
      l10n_util::GetStringUTF16(IDS_AGENT_SPACES_EMPTY_BODY)));
  empty_body->SetEnabledColor(nala::kColorTextSecondary);
  empty_body->SetMultiLine(true);
  empty_body->SetMaximumWidth(kEmptyMaxTextWidth);
  empty_body->SetHorizontalAlignment(gfx::ALIGN_CENTER);
  empty_body->SetProperty(views::kMarginsKey, gfx::Insets::TLBR(6, 0, 0, 0));
  empty_state_ = AddChildView(std::move(empty));

  model_ = std::make_unique<AgentSpacesModel>(base::BindRepeating(
      &AgentSpacesPane::Refresh, weak_factory_.GetWeakPtr()));
}

void AgentSpacesPane::Refresh() {
  if (!content_) {
    return;
  }
  const auto entries = model_->GetEntries();
  content_->Sync(entries);
  UpdateHeader(entries);
  InvalidateLayout();
}

void AgentSpacesPane::OnBack() {
  if (AgentSpacesModel::GoBack(browser_)) {
    Close();
  }
}

void AgentSpacesPane::OnNewSpace() {
  StartNewSpace(new_space_button_);
}

void AgentSpacesPane::StartNewSpace(views::View* anchor) {
  if (AgentSpacesModel::ProfileSlugs().size() > 1) {
    new_space_menu_ = std::make_unique<AgentNewSpaceMenu>(
        browser_, base::BindRepeating(&AgentSpacesPane::OnNewSpaceDone,
                                      weak_factory_.GetWeakPtr()));
    new_space_menu_->Run(anchor);
    return;
  }
  // The new space takes this window's place; the overview goes away with it.
  AgentSpacesModel::CreateUserSpace(
      browser_, base::BindOnce(&AgentSpacesPane::OnNewSpaceDone,
                               weak_factory_.GetWeakPtr()));
}

void AgentSpacesPane::OnNewSpaceDone(bool created) {
  // If no space could be made, stay here rather than dismiss the overview
  // without a word.
  if (created) {
    Close();
  }
}

void AgentSpacesPane::ShowAccessMenu() {
  access_menu_ = std::make_unique<AgentAccessMenu>(browser_);
  access_menu_->Run(access_button_);
}

void AgentSpacesPane::UpdateHeader(
    const std::vector<AgentSpacesModel::Entry>& entries) {
  using SpaceState = ai_chat::ExternalAgentTaskRegistry::SpaceState;
  const int running =
      static_cast<int>(std::ranges::count_if(entries, [](const auto& entry) {
        return entry.space.state == SpaceState::kAgentControl;
      }));
  count_chip_->SetText(l10n_util::GetPluralStringFUTF16(
      IDS_AGENT_OVERVIEW_COUNT, static_cast<int>(entries.size())));
  running_chip_->SetText(l10n_util::GetPluralStringFUTF16(
      IDS_AGENT_SPACES_RUNNING_COUNT, running));
  const bool any = !entries.empty();
  count_chip_->SetVisible(any);
  running_chip_->SetVisible(any);
  scroll_->SetVisible(any);
  empty_state_->SetVisible(!any);
  back_button_->SetVisible(AgentSpacesModel::CanGoBack(browser_));
}

void AgentSpacesPane::OnActivate(const AgentSpacesModel::Entry& entry) {
  // A space that has no tab yet stays here: there is nothing to open.
  if (AgentSpacesModel::Activate(entry, browser_)) {
    Close();
  }
}

void AgentSpacesPane::Close() {
  if (closing_) {
    return;
  }
  closing_ = true;
  Unregister();
  SetVisible(false);
  // Removed after the current event returns: this may run inside one of the
  // pane's own buttons.
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(
                     [](base::WeakPtr<AgentSpacesPane> pane) {
                       if (pane && pane->parent()) {
                         pane->parent()->RemoveChildViewT(pane.get());
                       }
                     },
                     weak_factory_.GetWeakPtr()));
}

void AgentSpacesPane::FitToContentArea() {
  if (!browser_view_ || !contents_container_) {
    return;
  }
  SetBoundsRect(
      views::View::ConvertRectToTarget(contents_container_, browser_view_,
                                       contents_container_->GetLocalBounds()));
}

void AgentSpacesPane::Layout(PassKey) {
  if (!header_) {
    return;
  }
  const int header_height =
      header_->GetPreferredSize(views::SizeBounds(width(), {})).height();
  header_->SetBounds(0, 0, width(), header_height);
  // Under the header, in line with its title.
  const int note_width = std::max(0, width() - 2 * kMargin - 4);
  const int note_height = note_->GetHeightForWidth(note_width);
  note_->SetBounds(kMargin + 4, header_height, note_width, note_height);
  const int top = header_height + note_height + 8;
  const gfx::Rect body(0, top, width(), std::max(0, height() - top));
  scroll_->SetBoundsRect(body);
  empty_state_->SetBoundsRect(body);
  // A scroll view does not size its contents: do it with the width that is
  // left once a vertical scrollbar, if any, has taken its share.
  const int content_width =
      std::max(0, width() - scroll_->GetScrollBarLayoutWidth());
  content_->SetSize(
      gfx::Size(content_width, content_->HeightForWidth(content_width)));
  columns_ = content_->columns();
}

bool AgentSpacesPane::OnKeyPressed(const ui::KeyEvent& event) {
  if (event.key_code() == ui::VKEY_ESCAPE) {
    Close();
    return true;
  }
  return false;
}

bool AgentSpacesPane::OnMousePressed(const ui::MouseEvent& event) {
  // Never let a click on the pane's empty space reach the page below.
  return true;
}

void AgentSpacesPane::AddedToWidget() {
  views::View::AddedToWidget();
  RequestFocus();
}

void AgentSpacesPane::OnViewBoundsChanged(views::View* observed_view) {
  FitToContentArea();
}

void AgentSpacesPane::OnViewIsDeleting(views::View* observed_view) {
  container_observation_.Reset();
  browser_view_observation_.Reset();
  contents_container_ = nullptr;
  browser_view_ = nullptr;
}

size_t AgentSpacesPane::CardCountForTesting() const {
  return content_ ? content_->card_count() : 0;
}

AgentSpaceCardView* AgentSpacesPane::GetCardForTesting(size_t index) const {
  return content_ ? content_->card(index) : nullptr;
}

views::View* AgentSpacesPane::GetNewSpaceCardForTesting() const {
  return content_ && content_->plus_card() &&
                 content_->plus_card()->GetVisible()
             ? content_->plus_card()
             : nullptr;
}

views::View* AgentSpacesPane::GetCloseButtonForTesting() const {
  return close_button_;
}

}  // namespace workspaces
#endif  // BUILDFLAG(ENABLE_BRAVE_AI_CHAT_AGENT_PROFILE)
