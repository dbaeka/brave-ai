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
#include "base/time/time.h"
#include "brave/browser/ai_chat/external_agent_task_registry.h"
#include "brave/browser/ai_chat/external_agent_task_registry_factory.h"
#include "brave/browser/ui/views/workspaces/agent_space_card_view.h"
#include "brave/browser/ui/views/workspaces/agent_spaces_overview_dialog.h"
#include "brave/ui/color/nala/nala_color_id.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "components/grit/brave_components_strings.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/base_window.h"
#include "ui/gfx/text_elider.h"
#endif

WorkspacesBubbleView::~WorkspacesBubbleView() = default;

#if BUILDFLAG(ENABLE_BRAVE_AI_CHAT_AGENT_PROFILE)
void WorkspacesBubbleView::RebuildAgentSpaces() {
  auto* registry =
      ai_chat::ExternalAgentTaskRegistryFactory::GetForProfile(profile_);
  if (!agent_container_ || !registry) {
    return;
  }
  agent_container_->RemoveAllChildViews();
  const auto spaces = registry->GetSpaces();
  views::View* agent_container = agent_container_.get();
  agent_container->SetLayoutManager(std::make_unique<views::BoxLayout>(
      views::BoxLayout::Orientation::kVertical, gfx::Insets(8), 4));
  auto* heading = agent_container->AddChildView(std::make_unique<views::Label>(
      l10n_util::GetStringUTF16(IDS_AGENT_SPACES_HEADING)));
  heading->SetHorizontalAlignment(gfx::ALIGN_LEFT);
  agent_container->AddChildView(std::make_unique<views::MdTextButton>(
      base::BindRepeating(&WorkspacesBubbleView::OnAgentOverview,
                          weak_factory_.GetWeakPtr()),
      l10n_util::GetStringUTF16(IDS_AGENT_OVERVIEW_BUTTON)));
  if (spaces.empty()) {
    auto* empty = agent_container->AddChildView(std::make_unique<views::Label>(
        l10n_util::GetStringUTF16(IDS_AGENT_SPACES_EMPTY)));
    empty->SetHorizontalAlignment(gfx::ALIGN_LEFT);
  }
  for (const auto& space : spaces) {
    auto* row = agent_container->AddChildView(std::make_unique<views::View>());
    row->SetLayoutManager(std::make_unique<views::BoxLayout>(
        views::BoxLayout::Orientation::kVertical, gfx::Insets(), 2));
    const int task_id = space.id.value();
    auto* name = row->AddChildView(std::make_unique<views::MdTextButton>(
        base::BindRepeating(&WorkspacesBubbleView::OnAgentSpaceSelected,
                            weak_factory_.GetWeakPtr(), task_id),
        space.name));
    name->SetElideBehavior(gfx::ELIDE_TAIL);
    name->SetTooltipText(space.name);
    name->SetEnabled(!space.tabs.empty());

    int status_id = IDS_AGENT_SPACE_USER_OWNED;
    if (space.state ==
        ai_chat::ExternalAgentTaskRegistry::SpaceState::kAgentControl) {
      status_id = IDS_AGENT_SPACE_RUNNING;
    } else if (space.state ==
               ai_chat::ExternalAgentTaskRegistry::SpaceState::kUserControl) {
      status_id = IDS_AGENT_SPACE_TAKEOVER;
    }
    auto* status = row->AddChildView(
        std::make_unique<views::Label>(l10n_util::GetStringUTF16(status_id)));
    status->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    auto refused = resume_refused_until_.find(task_id);
    const bool show_resume_refused = refused != resume_refused_until_.end() &&
                                     refused->second > base::TimeTicks::Now();
    if (show_resume_refused) {
      auto* message = row->AddChildView(std::make_unique<views::Label>(
          l10n_util::GetStringUTF16(IDS_AGENT_SPACE_RESUME_REFUSED)));
      message->SetHorizontalAlignment(gfx::ALIGN_LEFT);
      message->SetEnabledColor(nala::kColorSystemfeedbackWarningText);
    }
    if (show_resume_refused) {
      status->SetEnabledColor(nala::kColorSystemfeedbackWarningText);
    } else if (space.state ==
               ai_chat::ExternalAgentTaskRegistry::SpaceState::kAgentControl) {
      status->SetEnabledColor(nala::kColorSystemfeedbackInfoText);
    } else if (space.state ==
               ai_chat::ExternalAgentTaskRegistry::SpaceState::kUserControl) {
      status->SetEnabledColor(nala::kColorSystemfeedbackWarningText);
    }

    if (space.state !=
        ai_chat::ExternalAgentTaskRegistry::SpaceState::kUserOwned) {
      auto* actions = row->AddChildView(std::make_unique<views::View>());
      actions->SetLayoutManager(std::make_unique<views::BoxLayout>(
          views::BoxLayout::Orientation::kHorizontal, gfx::Insets(), 4));
      const bool resume =
          space.state ==
          ai_chat::ExternalAgentTaskRegistry::SpaceState::kUserControl;
      actions->AddChildView(std::make_unique<views::MdTextButton>(
          base::BindRepeating(&WorkspacesBubbleView::OnAgentSpaceControl,
                              weak_factory_.GetWeakPtr(), task_id, resume),
          l10n_util::GetStringUTF16(resume
                                        ? IDS_AGENT_SPACE_RETURN_BUTTON
                                        : IDS_AGENT_SPACE_TAKE_OVER_BUTTON)));
      actions->AddChildView(std::make_unique<views::MdTextButton>(
          base::BindRepeating(&WorkspacesBubbleView::OnAgentSpaceStop,
                              weak_factory_.GetWeakPtr(), task_id),
          l10n_util::GetStringUTF16(IDS_AGENT_SPACE_STOP_BUTTON)));
    }
  }
  for (const auto& [task_id, expiration] : resume_refused_until_) {
    const bool task_is_present = std::ranges::any_of(
        spaces,
        [task_id](const auto& space) { return space.id.value() == task_id; });
    if (!task_is_present && expiration > base::TimeTicks::Now()) {
      auto* message =
          agent_container->AddChildView(std::make_unique<views::Label>(
              l10n_util::GetStringUTF16(IDS_AGENT_SPACE_RESUME_REFUSED)));
      message->SetHorizontalAlignment(gfx::ALIGN_LEFT);
      message->SetEnabledColor(nala::kColorSystemfeedbackWarningText);
    }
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
  set_fixed_width(263);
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
  if (auto* registry =
          ai_chat::ExternalAgentTaskRegistryFactory::GetForProfile(profile)) {
    agent_container_ = contents->AddChildView(std::make_unique<views::View>());
    spaces_changed_subscription_ = registry->AddSpacesChangedCallback(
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
void WorkspacesBubbleView::OnAgentSpaceSelected(int task_id) {
  workspaces::ActivateAgentSpace(profile_, task_id, GetWidget());
}

// The spaces list refreshes from the registry's change callback, so these
// only issue the request.
void WorkspacesBubbleView::OnAgentSpaceControl(int task_id, bool resume) {
  auto* registry =
      ai_chat::ExternalAgentTaskRegistryFactory::GetForProfile(profile_);
  if (!registry) {
    return;
  }
  const actor::TaskId id(task_id);
  if (resume) {
    if (!registry->ResumeFromUser(id)) {
      resume_refused_until_[task_id] =
          base::TimeTicks::Now() + base::Seconds(4);
      ScheduleAgentSpacesRefresh();
      base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
          FROM_HERE,
          base::BindOnce(&WorkspacesBubbleView::ClearResumeRefused,
                         weak_factory_.GetWeakPtr(), task_id),
          base::Seconds(4));
    }
  } else {
    registry->PauseForUser(id);
  }
}

void WorkspacesBubbleView::ClearResumeRefused(int task_id) {
  auto it = resume_refused_until_.find(task_id);
  if (it != resume_refused_until_.end() &&
      it->second <= base::TimeTicks::Now()) {
    resume_refused_until_.erase(it);
    ScheduleAgentSpacesRefresh();
  }
}

void WorkspacesBubbleView::OnAgentOverview() {
  auto* anchor_widget =
      GetAnchorView() ? GetAnchorView()->GetWidget() : nullptr;
  workspaces::AgentSpacesOverviewDialog::Show(
      profile_,
      anchor_widget ? anchor_widget->GetNativeWindow() : gfx::NativeWindow());
}

void WorkspacesBubbleView::OnAgentSpaceStop(int task_id) {
  auto* registry =
      ai_chat::ExternalAgentTaskRegistryFactory::GetForProfile(profile_);
  if (registry) {
    registry->StopForUser(actor::TaskId(task_id));
  }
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
