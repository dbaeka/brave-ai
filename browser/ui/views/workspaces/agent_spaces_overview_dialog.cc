/* Copyright (c) 2026 The Brave Authors. All rights reserved.
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this file,
 * You can obtain one at https://mozilla.org/MPL/2.0/. */

#include "brave/browser/ui/views/workspaces/agent_spaces_overview_dialog.h"

#if BUILDFLAG(ENABLE_BRAVE_AI_CHAT_AGENT_PROFILE)
#include <algorithm>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/ptr_util.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/single_thread_task_runner.h"
#include "brave/browser/ai_chat/external_agent_task_registry_factory.h"
#include "brave/browser/ui/views/workspaces/agent_space_card_view.h"
#include "brave/ui/color/nala/nala_color_id.h"
#include "components/grit/brave_components_strings.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/mojom/dialog_button.mojom.h"
#include "ui/base/mojom/ui_base_types.mojom.h"
#include "ui/gfx/font.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/size.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/scroll_view.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/view.h"
#include "ui/views/widget/widget.h"

namespace workspaces {
namespace {

constexpr int kContentInset = 24;
constexpr int kSectionGap = 20;
constexpr int kGridGap = 20;
// The grid is about 900 dip window width minus the insets and the scrollbar;
// narrower than this it wraps from 3 columns to 2.
constexpr int kThreeColumnMinGridWidth = 820;
constexpr gfx::Size kDefaultSize(900, 650);
constexpr gfx::Size kMinimumSize(560, 420);

int ColumnsFor(int width) {
  return width >= kThreeColumnMinGridWidth ? 3 : 2;
}

int CellWidthFor(int width, int columns) {
  return std::max(0, (width - kGridGap * (columns - 1)) / columns);
}

class AgentOverviewContents : public views::View {
  METADATA_HEADER(AgentOverviewContents, views::View)

 public:
  gfx::Size GetMinimumSize() const override { return kMinimumSize; }
};

BEGIN_METADATA(AgentOverviewContents)
END_METADATA

// Lays the cards out in 3 columns, or 2 when narrower, each card as tall as
// its own content.
class AgentSpacesGrid : public views::View {
  METADATA_HEADER(AgentSpacesGrid, views::View)

 public:
  void Layout(PassKey) override {
    // A ScrollView leaves its contents at their preferred size, so fill the
    // viewport width ourselves and grow to fit the rows.
    if (parent()) {
      const int viewport_width = parent()->width();
      SetSize(gfx::Size(
          viewport_width,
          CalculatePreferredSize(views::SizeBounds(viewport_width, {}))
              .height()));
    }
    const int columns = ColumnsFor(width());
    const int cell_width = CellWidthFor(width(), columns);
    std::vector<int> row_bottoms;
    int index = 0;
    int y = 0;
    for (views::View* child : children()) {
      const int column = index % columns;
      const int height = HeightOf(child, cell_width);
      if (column == 0 && index > 0) {
        y = row_bottoms.back() + kGridGap;
      }
      if (column == 0) {
        row_bottoms.push_back(y + height);
      } else {
        row_bottoms.back() = std::max(row_bottoms.back(), y + height);
      }
      child->SetBounds(column * (cell_width + kGridGap), y, cell_width, height);
      ++index;
    }
  }

  gfx::Size CalculatePreferredSize(
      const views::SizeBounds& available_size) const override {
    const int width = available_size.width().value_or(kDefaultSize.width());
    const int columns = ColumnsFor(width);
    const int cell_width = CellWidthFor(width, columns);
    int total = 0;
    int row_height = 0;
    int index = 0;
    for (const views::View* child : children()) {
      row_height = std::max(row_height, HeightOf(child, cell_width));
      if (++index % columns == 0 ||
          index == static_cast<int>(children().size())) {
        total += row_height + (total > 0 ? kGridGap : 0);
        row_height = 0;
      }
    }
    return gfx::Size(width, total);
  }

 private:
  static int HeightOf(const views::View* child, int cell_width) {
    if (const auto* card = views::AsViewClass<AgentSpaceCardView>(child)) {
      return card->CalculateHeightForWidth(cell_width);
    }
    return child->GetPreferredSize().height();
  }
};

BEGIN_METADATA(AgentSpacesGrid)
END_METADATA

// Owns the overview's delegate and widget, and deletes itself once the window
// closes. At most one is open at a time.
class AgentSpacesOverviewWindow {
 public:
  static views::Widget* Show(Profile* profile, gfx::NativeWindow parent) {
    if (open_window_) {
      open_window_->widget_->Activate();
      return open_window_->widget_.get();
    }
    return (new AgentSpacesOverviewWindow(profile, parent))->widget_.get();
  }

  static views::Widget* GetOpenWidget() {
    return open_window_ ? open_window_->widget_.get() : nullptr;
  }

  ~AgentSpacesOverviewWindow() = default;

 private:
  AgentSpacesOverviewWindow(Profile* profile, gfx::NativeWindow parent)
      : dialog_(std::make_unique<AgentSpacesOverviewDialog>(profile)) {
    open_window_ = this;
    widget_.reset(views::DialogDelegate::CreateDialogWidget(
        dialog_.get(), parent, gfx::NativeView()));
    widget_->MakeCloseSynchronous(base::BindOnce(
        &AgentSpacesOverviewWindow::OnClosed, base::Unretained(this)));
    widget_->Show();
  }

  void OnClosed(views::Widget::ClosedReason) {
    open_window_ = nullptr;
    // The widget must go before its delegate (member order) and not while
    // the close request is still unwinding.
    base::SingleThreadTaskRunner::GetCurrentDefault()->DeleteSoon(FROM_HERE,
                                                                  this);
  }

  static inline AgentSpacesOverviewWindow* open_window_ = nullptr;

  std::unique_ptr<AgentSpacesOverviewDialog> dialog_;
  std::unique_ptr<views::Widget> widget_;
};

}  // namespace

AgentSpacesOverviewDialog::AgentSpacesOverviewDialog(Profile* profile)
    : profile_(profile) {
  SetOwnershipOfNewWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  SetTitle(l10n_util::GetStringUTF16(IDS_AGENT_OVERVIEW_TITLE));
  SetAccessibleTitle(l10n_util::GetStringUTF16(IDS_AGENT_OVERVIEW_TITLE));
  SetModalType(ui::mojom::ModalType::kNone);
  SetCanResize(true);
  SetCanMaximize(true);
  SetButtons(static_cast<int>(ui::mojom::DialogButton::kNone));

  auto contents = std::make_unique<AgentOverviewContents>();
  auto* layout = contents->SetLayoutManager(std::make_unique<views::BoxLayout>(
      views::BoxLayout::Orientation::kVertical, gfx::Insets(kContentInset),
      kSectionGap));
  layout->set_cross_axis_alignment(
      views::BoxLayout::CrossAxisAlignment::kStretch);

  auto* count = contents->AddChildView(std::make_unique<views::Label>());
  count_label_ = count;
  count->SetHorizontalAlignment(gfx::ALIGN_CENTER);
  count->SetEnabledColor(nala::kColorTextSecondary);
  count->SetFontList(count->font_list().DeriveWithSizeDelta(2).DeriveWithWeight(
      gfx::Font::Weight::MEDIUM));

  auto* empty = contents->AddChildView(std::make_unique<views::Label>(
      l10n_util::GetStringUTF16(IDS_AGENT_SPACES_EMPTY)));
  empty_label_ = empty;
  empty->SetEnabledColor(nala::kColorTextTertiary);
  empty->SetVisible(false);

  auto* scroll = contents->AddChildView(std::make_unique<views::ScrollView>());
  scroll->SetHorizontalScrollBarMode(
      views::ScrollView::ScrollBarMode::kDisabled);
  scroll->SetDrawOverflowIndicator(false);
  grid_ = scroll->SetContents(std::make_unique<AgentSpacesGrid>());
  layout->SetFlexForView(scroll, 1);

  contents->SetPreferredSize(kDefaultSize);
  SetContentsView(std::move(contents));

  if (auto* registry =
          ai_chat::ExternalAgentTaskRegistryFactory::GetForProfile(profile_)) {
    spaces_changed_subscription_ = registry->AddSpacesChangedCallback(
        base::BindRepeating(&AgentSpacesOverviewDialog::ScheduleRefresh,
                            weak_factory_.GetWeakPtr()));
    RebuildSpaces();
  }
}

AgentSpacesOverviewDialog::~AgentSpacesOverviewDialog() = default;

// static
views::Widget* AgentSpacesOverviewDialog::Show(Profile* profile,
                                               gfx::NativeWindow parent) {
  return AgentSpacesOverviewWindow::Show(profile, parent);
}

// static
views::Widget* AgentSpacesOverviewDialog::GetOpenWidgetForTesting() {
  return AgentSpacesOverviewWindow::GetOpenWidget();
}

void AgentSpacesOverviewDialog::RebuildSpaces() {
  auto* registry =
      ai_chat::ExternalAgentTaskRegistryFactory::GetForProfile(profile_);
  if (!registry || !grid_) {
    return;
  }
  grid_->RemoveAllChildViews();
  const auto spaces = registry->GetSpaces();
  count_label_->SetText(l10n_util::GetPluralStringFUTF16(
      IDS_AGENT_OVERVIEW_COUNT, static_cast<int>(spaces.size())));
  empty_label_->SetVisible(spaces.empty());
  for (const auto& space : spaces) {
    grid_->AddChildView(std::make_unique<AgentSpaceCardView>(profile_, space));
  }
  grid_->InvalidateLayout();
}

void AgentSpacesOverviewDialog::ScheduleRefresh() {
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&AgentSpacesOverviewDialog::RebuildSpaces,
                                weak_factory_.GetWeakPtr()));
}

}  // namespace workspaces
#endif
