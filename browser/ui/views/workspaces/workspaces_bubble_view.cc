/* Copyright (c) 2026 The Brave Authors. All rights reserved.
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this file,
 * You can obtain one at https://mozilla.org/MPL/2.0/. */

#include "brave/browser/ui/views/workspaces/workspaces_bubble_view.h"

#include <algorithm>
#include <memory>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/task/sequenced_task_runner.h"
#include "brave/browser/ui/views/workspaces/workspace_row_view.h"
#include "brave/browser/workspaces/workspace_service.h"
#include "brave/browser/workspaces/workspace_service_factory.h"
#include "brave/components/ai_chat/core/common/buildflags/buildflags.h"
#include "brave/grit/brave_generated_resources.h"
#include "components/constrained_window/constrained_window_views.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/models/dialog_model.h"
#include "ui/base/models/dialog_model_field.h"
#include "ui/base/mojom/dialog_button.mojom.h"
#include "ui/gfx/font.h"
#include "ui/gfx/font_list.h"
#include "ui/views/bubble/bubble_border.h"
#include "ui/views/controls/button/md_text_button.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/separator.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/widget/widget.h"

#if BUILDFLAG(ENABLE_BRAVE_AI_CHAT_AGENT_PROFILE)
#include "brave/browser/ui/views/workspaces/agent_space_menu_row.h"
#include "brave/browser/ui/views/workspaces/agent_spaces_model.h"
#include "brave/browser/ui/views/workspaces/agent_spaces_pane.h"
#include "brave/components/ai_chat/core/common/features.h"
#include "brave/ui/color/nala/nala_color_id.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "components/grit/brave_components_strings.h"
#include "ui/views/layout/flex_layout_types.h"
#include "ui/views/layout/flex_layout_view.h"
#endif

WorkspacesBubbleView::~WorkspacesBubbleView() = default;

#if BUILDFLAG(ENABLE_BRAVE_AI_CHAT_AGENT_PROFILE)
namespace {

// The browser window the bubble is anchored in; null without one.
BrowserWindowInterface* AnchorBrowser(views::View* anchor) {
  views::Widget* widget = anchor ? anchor->GetWidget() : nullptr;
  BrowserView* browser_view = widget
                                  ? BrowserView::GetBrowserViewForNativeWindow(
                                        widget->GetNativeWindow())
                                  : nullptr;
  return browser_view ? browser_view->browser() : nullptr;
}

}  // namespace

void WorkspacesBubbleView::RebuildAgentSpaces() {
  if (!agent_container_ || !agent_model_) {
    return;
  }
  agent_container_->RemoveAllChildViews();
  const auto entries = agent_model_->GetEntries();
  // The section is for windows where agents are at work, and for the agent
  // browsing windows themselves, where it explains the empty state.
  // Always: the user can make a space of their own from any window.
  const bool show = true;
  agent_container_->SetVisible(show);
  if (show) {
    agent_container_->SetLayoutManager(std::make_unique<views::BoxLayout>(
        views::BoxLayout::Orientation::kVertical, gfx::Insets::VH(6, 8), 2));

    auto* header =
        agent_container_->AddChildView(std::make_unique<views::View>());
    auto* header_layout =
        header->SetLayoutManager(std::make_unique<views::BoxLayout>(
            views::BoxLayout::Orientation::kHorizontal));
    header_layout->set_cross_axis_alignment(
        views::BoxLayout::CrossAxisAlignment::kCenter);
    auto* heading = header->AddChildView(std::make_unique<views::Label>(
        l10n_util::GetStringUTF16(IDS_AGENT_SPACES_HEADING)));
    heading->SetSubpixelRenderingEnabled(false);
    heading->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    heading->SetEnabledColor(nala::kColorTextPrimary);
    heading->SetFontList(
        heading->font_list().DeriveWithWeight(gfx::Font::Weight::SEMIBOLD));
    heading->SetProperty(views::kMarginsKey, gfx::Insets::TLBR(0, 10, 0, 0));
    header_layout->SetFlexForView(heading, 1);
    // The menu is narrow: three text buttons do not fit side by side (the
    // last one was cut to "Ov…"), so "Back to my window" gets a row of its own
    // and the other two share the next.
    const auto add_row = [this]() {
      auto* row =
          agent_container_->AddChildView(std::make_unique<views::View>());
      auto* row_layout =
          row->SetLayoutManager(std::make_unique<views::BoxLayout>(
              views::BoxLayout::Orientation::kHorizontal, gfx::Insets(), 4));
      row_layout->set_cross_axis_alignment(
          views::BoxLayout::CrossAxisAlignment::kCenter);
      return row;
    };
    BrowserWindowInterface* current = AnchorBrowser(GetAnchorView());
    if (current && workspaces::AgentSpacesModel::CanGoBack(current)) {
      auto* back =
          add_row()->AddChildView(std::make_unique<views::MdTextButton>(
              base::BindRepeating(&WorkspacesBubbleView::OnAgentBack,
                                  weak_factory_.GetWeakPtr()),
              l10n_util::GetStringUTF16(IDS_AGENT_BACK_TO_WINDOW)));
      back->SetStyle(ui::ButtonStyle::kText);
    }
    auto* actions = add_row();
    auto* create = actions->AddChildView(std::make_unique<views::MdTextButton>(
        base::BindRepeating(&WorkspacesBubbleView::OnAgentNewSpace,
                            weak_factory_.GetWeakPtr()),
        l10n_util::GetStringUTF16(IDS_AGENT_NEW_SPACE_BUTTON)));
    create->SetStyle(ui::ButtonStyle::kText);
    auto* overview =
        actions->AddChildView(std::make_unique<views::MdTextButton>(
            base::BindRepeating(&WorkspacesBubbleView::OnAgentOverview,
                                weak_factory_.GetWeakPtr()),
            l10n_util::GetStringUTF16(IDS_AGENT_OVERVIEW_BUTTON)));
    overview->SetStyle(ui::ButtonStyle::kText);

    if (entries.empty()) {
      auto* empty =
          agent_container_->AddChildView(std::make_unique<views::Label>(
              l10n_util::GetStringUTF16(IDS_AGENT_SPACES_EMPTY)));
      empty->SetSubpixelRenderingEnabled(false);
      empty->SetHorizontalAlignment(gfx::ALIGN_LEFT);
      empty->SetEnabledColor(nala::kColorTextSecondary);
      empty->SetProperty(views::kMarginsKey, gfx::Insets::TLBR(2, 10, 6, 0));
    }
    BrowserWindowInterface* from = AnchorBrowser(GetAnchorView());
    for (const auto& entry : entries) {
      agent_container_->AddChildView(
          std::make_unique<workspaces::AgentSpaceMenuRow>(
              entry, from,
              base::BindRepeating(
                  [](base::WeakPtr<WorkspacesBubbleView> bubble) {
                    if (bubble && bubble->GetWidget()) {
                      bubble->GetWidget()->Close();
                    }
                  },
                  weak_factory_.GetWeakPtr())));
    }
  }
  // The section can appear or disappear while the menu is open.
  if (GetWidget()) {
    SizeToContents();
  }
}

void WorkspacesBubbleView::ScheduleAgentSpacesRefresh() {
  // Rebuild after the current click returns: rebuilding inside a button's own
  // callback would delete that button mid-dispatch.
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&WorkspacesBubbleView::RebuildAgentSpaces,
                                weak_factory_.GetWeakPtr()));
}
#endif

WorkspacesBubbleView::WorkspacesBubbleView(
    views::View* anchor_view,
    Profile* profile,
    base::RepeatingClosure on_save_workspace)
    : BubbleDialogDelegate(anchor_view, views::BubbleBorder::TOP_LEFT),
      profile_(profile),
      on_save_workspace_(std::move(on_save_workspace)) {
  SetButtons(static_cast<int>(ui::mojom::DialogButton::kNone));
  SetShowCloseButton(false);
  set_margins(gfx::Insets());
  int width = 263;
#if BUILDFLAG(ENABLE_BRAVE_AI_CHAT_AGENT_PROFILE)
  if (ai_chat::features::IsAIChatAgentProfileEnabled()) {
    // Room for a space's name, what it is doing and its buttons.
    width = 340;
  }
#endif
  set_fixed_width(width);
  set_internal_name(kWidgetName);

  auto contents = std::make_unique<views::View>();
  contents->SetLayoutManager(std::make_unique<views::BoxLayout>(
      views::BoxLayout::Orientation::kVertical,
      /*inside_border_insets=*/gfx::Insets(),
      /*between_child_spacing=*/0));

  auto* service = WorkspaceServiceFactory::GetForProfile(profile);
  std::vector<WorkspaceMetadata> workspaces;
  if (service) {
    workspaces = service->ListWorkspaces();
  }
  auto* workspaces_container =
      contents->AddChildView(std::make_unique<views::View>());
  workspaces_container->SetLayoutManager(std::make_unique<views::BoxLayout>(
      views::BoxLayout::Orientation::kVertical));
  workspaces_container->SetProperty(views::kMarginsKey, gfx::Insets(2));
  if (service && workspaces.empty()) {
    auto* empty_title =
        workspaces_container->AddChildView(std::make_unique<views::Label>(
            l10n_util::GetStringUTF16(IDS_WORKSPACES_BUBBLE_EMPTY_TITLE)));
    const gfx::FontList& base_font = empty_title->font_list();
    empty_title->SetFontList(
        base_font.Derive(kTitleFontSize - base_font.GetFontSize(),
                         base_font.GetFontStyle(), gfx::Font::Weight::BOLD));
    empty_title->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    empty_title->SetProperty(views::kMarginsKey, gfx::Insets::TLBR(8, 8, 4, 8));

    auto* empty_body =
        workspaces_container->AddChildView(std::make_unique<views::Label>(
            l10n_util::GetStringUTF16(IDS_WORKSPACES_BUBBLE_EMPTY_BODY)));
    empty_body->SetMultiLine(true);
    empty_body->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    empty_body->SetProperty(views::kMarginsKey, gfx::Insets::TLBR(0, 8, 8, 8));
  } else {
    for (const auto& workspace : workspaces) {
      workspaces_container->AddChildView(std::make_unique<WorkspaceRowView>(
          workspace,
          base::BindRepeating(&WorkspacesBubbleView::OnWorkspaceSelected,
                              weak_factory_.GetWeakPtr(), workspace.name),
          base::BindRepeating(&WorkspacesBubbleView::OnDeleteClicked,
                              weak_factory_.GetWeakPtr(), workspace.name)));
    }
  }

#if BUILDFLAG(ENABLE_BRAVE_AI_CHAT_AGENT_PROFILE)
  if (ai_chat::features::IsAIChatAgentProfileEnabled()) {
    agent_container_ = contents->AddChildView(std::make_unique<views::View>());
    agent_model_ = std::make_unique<workspaces::AgentSpacesModel>(
        base::BindRepeating(&WorkspacesBubbleView::ScheduleAgentSpacesRefresh,
                            weak_factory_.GetWeakPtr()));
    RebuildAgentSpaces();
  }
#endif

  auto* separator =
      contents->AddChildView(std::make_unique<views::Separator>());
  separator->SetVisible(service != nullptr);

  // Bottom action row: Settings + Save.
  auto* button_row = contents->AddChildView(std::make_unique<views::View>());
  button_row->SetVisible(service != nullptr);
  auto* button_row_layout =
      button_row->SetLayoutManager(std::make_unique<views::BoxLayout>(
          views::BoxLayout::Orientation::kHorizontal,
          /*inside_border_insets=*/gfx::Insets(),
          /*between_child_spacing=*/0));
  button_row->SetProperty(views::kMarginsKey, gfx::Insets(8));

  auto* settings_button =
      button_row->AddChildView(std::make_unique<views::MdTextButton>(
          views::Button::PressedCallback(),
          l10n_util::GetStringUTF16(IDS_WORKSPACES_BUBBLE_SETTINGS_BUTTON)));
  settings_button->SetEnabled(false);
  settings_button->SetProperty(views::kMarginsKey, gfx::Insets(4));
  button_row_layout->SetFlexForView(settings_button, 1);

  auto* new_space_button =
      button_row->AddChildView(std::make_unique<views::MdTextButton>(
          base::BindRepeating(&WorkspacesBubbleView::OnSaveClicked,
                              weak_factory_.GetWeakPtr()),
          l10n_util::GetStringUTF16(IDS_WORKSPACES_BUBBLE_SAVE_BUTTON)));
  new_space_button->SetStyle(ui::ButtonStyle::kProminent);
  new_space_button->SetProperty(views::kMarginsKey, gfx::Insets(4));
  button_row_layout->SetFlexForView(new_space_button, 1);

  SetContentsView(std::move(contents));
}

#if BUILDFLAG(ENABLE_BRAVE_AI_CHAT_AGENT_PROFILE)
void WorkspacesBubbleView::OnAgentBack() {
  BrowserWindowInterface* browser = AnchorBrowser(GetAnchorView());
  if (browser && workspaces::AgentSpacesModel::GoBack(browser)) {
    GetWidget()->Close();
  }
}

void WorkspacesBubbleView::OnAgentNewSpace() {
  BrowserWindowInterface* browser = AnchorBrowser(GetAnchorView());
  if (!browser) {
    return;
  }
  workspaces::AgentSpacesModel::CreateUserSpace(browser, base::DoNothing());
  GetWidget()->Close();
}

void WorkspacesBubbleView::OnAgentOverview() {
  BrowserWindowInterface* browser = AnchorBrowser(GetAnchorView());
  if (!browser || !workspaces::AgentSpacesPane::Show(browser)) {
    return;
  }
  // The pane takes over from the menu.
  GetWidget()->Close();
}
#endif

void WorkspacesBubbleView::OnSaveClicked() {
  if (on_save_workspace_) {
    on_save_workspace_.Run();
  }
  GetWidget()->Close();
}

void WorkspacesBubbleView::OnWorkspaceSelected(const std::string& name) {
  auto* service = WorkspaceServiceFactory::GetForProfile(profile_);
  CHECK(service);
  service->RestoreWorkspace(name);
  GetWidget()->Close();
}

void WorkspacesBubbleView::OnDeleteClicked(const std::string& name) {
  auto* service = WorkspaceServiceFactory::GetForProfile(profile_);
  CHECK(service);

  // The bubble closes once the modal confirmation appears; binding the
  // service's WeakPtr directly to the member function makes the delete
  // independent of the bubble's lifetime and gets auto-cancellation for free.
  auto dialog =
      ui::DialogModel::Builder()
          .SetTitle(
              l10n_util::GetStringUTF16(IDS_WORKSPACE_DELETE_CONFIRM_TITLE))
          .AddParagraph(ui::DialogModelLabel(
              l10n_util::GetStringUTF16(IDS_WORKSPACE_DELETE_CONFIRM_BODY)))
          .AddOkButton(base::BindOnce(&WorkspaceService::DeleteWorkspace,
                                      service->GetWeakPtr(), name),
                       ui::DialogModel::Button::Params()
                           .SetLabel(l10n_util::GetStringUTF16(
                               IDS_WORKSPACE_DELETE_CONFIRM_DELETE_BUTTON))
                           .SetStyle(ui::ButtonStyle::kProminent))
          .AddCancelButton(base::DoNothing(),
                           ui::DialogModel::Button::Params().SetLabel(
                               l10n_util::GetStringUTF16(
                                   IDS_WORKSPACE_DIALOG_CANCEL_BUTTON)))
          .Build();

  constrained_window::ShowBrowserModal(
      std::move(dialog), GetAnchorView()->GetWidget()->GetNativeWindow());
  GetWidget()->Close();
}
