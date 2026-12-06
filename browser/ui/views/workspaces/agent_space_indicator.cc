/* Copyright (c) 2026 The Brave Authors. All rights reserved.
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this file,
 * You can obtain one at https://mozilla.org/MPL/2.0/. */

#include "brave/browser/ui/views/workspaces/agent_space_indicator.h"

#if BUILDFLAG(ENABLE_BRAVE_AI_CHAT_AGENT_PROFILE)
#include <algorithm>
#include <utility>

#include "base/functional/bind.h"
#include "brave/browser/ui/views/workspaces/agent_spaces_pane.h"
#include "brave/components/ai_chat/core/common/features.h"
#include "brave/components/constants/ai_chat_agent_profile.h"
#include "brave/ui/color/nala/nala_color_id.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "components/grit/brave_components_strings.h"
#include "components/tabs/public/tab_interface.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/gfx/font.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/background.h"
#include "ui/views/controls/focus_ring.h"
#include "ui/views/controls/highlight_path_generator.h"
#include "ui/views/controls/label.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/view_class_properties.h"

namespace workspaces {
namespace {

constexpr int kDotSize = 8;
constexpr int kMaxNameWidth = 150;
constexpr int kRadius = 12;

}  // namespace

BEGIN_METADATA(AgentSpaceIndicator)
END_METADATA

AgentSpaceIndicator::AgentSpaceIndicator(BrowserWindowInterface* browser)
    : views::Button(base::BindRepeating(&AgentSpaceIndicator::OnPressed,
                                        base::Unretained(this))),
      browser_(browser) {
  auto* layout = SetLayoutManager(std::make_unique<views::BoxLayout>(
      views::BoxLayout::Orientation::kHorizontal, gfx::Insets::VH(3, 10), 6));
  layout->set_cross_axis_alignment(
      views::BoxLayout::CrossAxisAlignment::kCenter);
  SetBackground(views::CreateRoundedRectBackground(
      nala::kColorContainerHighlight, kRadius));
  SetFocusBehavior(FocusBehavior::ALWAYS);
  views::InstallRoundRectHighlightPathGenerator(this, gfx::Insets(), kRadius);

  dot_ = AddChildView(std::make_unique<views::View>());
  dot_->SetPreferredSize(gfx::Size(kDotSize, kDotSize));

  // Tab strip regions paint on layers: subpixel text needs an opaque backdrop.
  title_ = AddChildView(std::make_unique<views::Label>());
  title_->SetSubpixelRenderingEnabled(false);
  title_->SetEnabledColor(nala::kColorTextPrimary);
  title_->SetElideBehavior(gfx::ELIDE_TAIL);
  title_->SetMaximumWidthSingleLine(kMaxNameWidth);
  title_->SetFontList(
      title_->font_list().DeriveWithWeight(gfx::Font::Weight::SEMIBOLD));

  profile_ = AddChildView(std::make_unique<views::Label>());
  profile_->SetSubpixelRenderingEnabled(false);
  profile_->SetEnabledColor(nala::kColorTextSecondary);
  profile_->SetElideBehavior(gfx::ELIDE_TAIL);
  profile_->SetMaximumWidthSingleLine(kMaxNameWidth);

  views::FocusRing::Install(this);

  model_ = std::make_unique<AgentSpacesModel>(base::BindRepeating(
      &AgentSpaceIndicator::Refresh, weak_factory_.GetWeakPtr()));
  // The observer unregisters itself when destroyed or when the model is.
  if (TabStripModel* strip = browser_->GetTabStripModel()) {
    strip->AddObserver(this);
  }
  Refresh();
}

AgentSpaceIndicator::~AgentSpaceIndicator() = default;

void AgentSpaceIndicator::Refresh() {
  Profile* profile = browser_->GetProfile();
  const TabStripModel* strip = browser_->GetTabStripModel();
  const tabs::TabInterface* active = strip ? strip->GetActiveTab() : nullptr;

  // The space the current tab belongs to, if any.
  const AgentSpacesModel::Entry* current = nullptr;
  const std::vector<AgentSpacesModel::Entry> entries = model_->GetEntries();
  if (active) {
    for (const auto& entry : entries) {
      if (entry.profile_path == profile->GetPath() &&
          std::ranges::find(entry.space.tabs, active->GetHandle()) !=
              entry.space.tabs.end()) {
        current = &entry;
        break;
      }
    }
  }

  AgentSpacesModel::Entry window_profile;
  window_profile.slug =
      brave::GetAIChatAgentProfileSlug(profile->GetPath()).value_or("");
  const std::u16string profile_label = window_profile.ProfileLabel();

  if (current) {
    title_->SetText(current->space.name);
    profile_->SetText(profile_label);
    profile_->SetVisible(true);
    dot_->SetVisible(true);
    dot_->SetBackground(views::CreateRoundedRectBackground(
        current->StatusColor(), kDotSize / 2));
    const std::u16string tooltip = l10n_util::GetStringFUTF16(
        IDS_AGENT_INDICATOR_TOOLTIP_SPACE, current->space.name, profile_label);
    SetTooltipText(tooltip);
    GetViewAccessibility().SetName(tooltip);
  } else {
    title_->SetText(profile_label);
    profile_->SetText(std::u16string());
    profile_->SetVisible(false);
    dot_->SetVisible(false);
    const std::u16string tooltip = l10n_util::GetStringFUTF16(
        IDS_AGENT_INDICATOR_TOOLTIP_PROFILE, profile_label);
    SetTooltipText(tooltip);
    GetViewAccessibility().SetName(tooltip);
  }
  InvalidateLayout();
}

std::u16string AgentSpaceIndicator::GetTitleForTesting() const {
  return std::u16string(title_->GetText());
}

std::u16string AgentSpaceIndicator::GetProfileForTesting() const {
  return std::u16string(profile_->GetText());
}

void AgentSpaceIndicator::OnTabStripModelChanged(
    TabStripModel* tab_strip_model,
    const TabStripModelChange& change,
    const TabStripSelectionChange& selection) {
  Refresh();
}

void AgentSpaceIndicator::OnPressed() {
  AgentSpacesPane::Show(browser_);
}

std::unique_ptr<views::View> CreateAgentSpaceIndicatorIfNeeded(
    BrowserWindowInterface* browser) {
  Profile* profile = browser->GetProfile();
  if (!ai_chat::features::IsAIChatAgentProfileEnabled() ||
      !profile->IsAIChatAgent() || profile->IsOffTheRecord() ||
      browser->GetType() != BrowserWindowInterface::Type::TYPE_NORMAL) {
    return nullptr;
  }
  return std::make_unique<AgentSpaceIndicator>(browser);
}

}  // namespace workspaces
#endif  // BUILDFLAG(ENABLE_BRAVE_AI_CHAT_AGENT_PROFILE)
