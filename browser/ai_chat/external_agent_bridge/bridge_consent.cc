// Copyright (c) 2026 The Brave Authors. All rights reserved.
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this file,
// You can obtain one at https://mozilla.org/MPL/2.0/.

#include "brave/browser/ai_chat/external_agent_bridge/bridge_consent.h"

#include <memory>
#include <optional>
#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/weak_ptr.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "components/constrained_window/constrained_window_views.h"
#include "components/grit/brave_components_strings.h"
#include "ui/base/base_window.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/mojom/dialog_button.mojom.h"
#include "ui/base/mojom/ui_base_types.mojom.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/native_ui_types.h"
#include "ui/views/controls/label.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/view.h"
#include "ui/views/widget/widget.h"
#include "ui/views/window/dialog_delegate.h"

namespace ai_chat::external_agent_bridge {
namespace {

BridgeConsentPrompter* g_prompter_override = nullptr;

constexpr int kDialogBodyWidth = 380;

class ConsentDialog : public views::DialogDelegate {
 public:
  ConsentDialog(ConsentKind kind,
                const std::string& client,
                const std::string& origin,
                const std::string& task,
                const std::string& profile_label,
                base::RepeatingCallback<void(bool)> resolve) {
    // The ConsentRequest that owns this dialog also owns its widget.
    SetOwnershipOfNewWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
    const bool app = kind == ConsentKind::kApp;
    SetTitle(
        app ? l10n_util::GetStringFUTF16(IDS_AGENT_BRIDGE_CONSENT_APP_TITLE,
                                         base::UTF8ToUTF16(client))
            : l10n_util::GetStringFUTF16(IDS_AGENT_BRIDGE_CONSENT_SITE_TITLE,
                                         base::UTF8ToUTF16(client),
                                         base::UTF8ToUTF16(origin)));
    SetModalType(ui::mojom::ModalType::kWindow);
    SetButtons(static_cast<int>(ui::mojom::DialogButton::kOk) |
               static_cast<int>(ui::mojom::DialogButton::kCancel));
    SetButtonLabel(
        ui::mojom::DialogButton::kOk,
        l10n_util::GetStringUTF16(app ? IDS_AGENT_BRIDGE_CONSENT_ALLOW_APP
                                      : IDS_AGENT_BRIDGE_CONSENT_ALLOW_ONCE));
    SetButtonLabel(ui::mojom::DialogButton::kCancel,
                   l10n_util::GetStringUTF16(IDS_AGENT_BRIDGE_CONSENT_DENY));
    // Enter must never grant control: Deny is the default.
    SetDefaultButton(static_cast<int>(ui::mojom::DialogButton::kCancel));
    SetAcceptCallback(base::BindOnce(resolve, true));
    SetCancelCallback(base::BindOnce(resolve, false));
    SetCloseCallback(base::BindOnce(resolve, false));

    auto contents = std::make_unique<views::View>();
    contents->SetLayoutManager(std::make_unique<views::BoxLayout>(
        views::BoxLayout::Orientation::kVertical, gfx::Insets(16), 8));
    auto* body = contents->AddChildView(
        std::make_unique<views::Label>(l10n_util::GetStringFUTF16(
            app ? IDS_AGENT_BRIDGE_CONSENT_APP_BODY
                : IDS_AGENT_BRIDGE_CONSENT_SITE_BODY,
            base::UTF8ToUTF16(origin), base::UTF8ToUTF16(task),
            base::UTF8ToUTF16(profile_label))));
    body->SetMultiLine(true);
    body->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    body->SetMaximumWidth(kDialogBodyWidth);
    SetContentsView(std::move(contents));
  }

  ~ConsentDialog() override = default;
};

// Owns one prompt's dialog and widget, and deletes itself once the widget has
// closed.
class ConsentRequest {
 public:
  static base::OnceClosure Start(gfx::NativeWindow parent,
                                 ConsentKind kind,
                                 const std::string& client,
                                 const std::string& origin,
                                 const std::string& task,
                                 const std::string& profile_label,
                                 BridgeConsentPrompter::Callback callback) {
    // Owns itself; see OnClosed().
    auto* request = new ConsentRequest(parent, kind, client, origin, task,
                                       profile_label, std::move(callback));
    return base::BindOnce(&ConsentRequest::Dismiss,
                          request->weak_factory_.GetWeakPtr());
  }

  ~ConsentRequest() = default;

 private:
  ConsentRequest(gfx::NativeWindow parent,
                 ConsentKind kind,
                 const std::string& client,
                 const std::string& origin,
                 const std::string& task,
                 const std::string& profile_label,
                 BridgeConsentPrompter::Callback callback)
      : callback_(std::move(callback)),
        dialog_(std::make_unique<ConsentDialog>(
            kind,
            client,
            origin,
            task,
            profile_label,
            base::BindRepeating(&ConsentRequest::Resolve,
                                base::Unretained(this)))) {
    widget_.reset(constrained_window::CreateBrowserModalDialogViews(
        dialog_.get(), parent));
    widget_->MakeCloseSynchronous(
        base::BindOnce(&ConsentRequest::OnClosed, base::Unretained(this)));
    widget_->Show();
  }

  void Resolve(bool allow) {
    if (callback_) {
      std::move(callback_).Run(allow);
    }
  }

  void Dismiss() {
    if (!closed_) {
      widget_->Close();
    }
  }

  // Runs for every way the widget closes: Allow, Deny, Escape, the close
  // button, or Dismiss().
  void OnClosed(views::Widget::ClosedReason) {
    closed_ = true;
    Resolve(false);  // No-op when the user already answered.
    // The widget must be destroyed before its delegate (member order) and not
    // while this close request is still unwinding.
    base::SingleThreadTaskRunner::GetCurrentDefault()->DeleteSoon(FROM_HERE,
                                                                  this);
  }

  BridgeConsentPrompter::Callback callback_;
  bool closed_ = false;
  std::unique_ptr<ConsentDialog> dialog_;
  std::unique_ptr<views::Widget> widget_;
  base::WeakPtrFactory<ConsentRequest> weak_factory_{this};
};

// The window the user was last in: that is where they will see the prompt.
std::optional<gfx::NativeWindow> FindParentWindow() {
  BrowserWindowInterface* browser =
      GlobalBrowserCollection::GetInstance()->GetLastActiveBrowser();
  if (!browser || !browser->GetWindow()) {
    return std::nullopt;
  }
  return browser->GetWindow()->GetNativeWindow();
}

class ProductionConsentPrompter : public BridgeConsentPrompter {
 public:
  base::OnceClosure Prompt(Profile*,
                           ConsentKind kind,
                           std::string client_name,
                           std::string origin,
                           std::string task_name,
                           std::string profile_label,
                           Callback callback) override {
    std::optional<gfx::NativeWindow> parent = FindParentWindow();
    if (!parent) {
      // Nowhere to ask: deny rather than guess.
      base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE, base::BindOnce(std::move(callback), false));
      return base::DoNothing();
    }
    return ConsentRequest::Start(*parent, kind, client_name, origin, task_name,
                                 profile_label, std::move(callback));
  }
};

}  // namespace

std::unique_ptr<BridgeConsentPrompter> CreateBridgeConsentPrompter() {
  return std::make_unique<ProductionConsentPrompter>();
}

ScopedConsentPrompterForTesting::ScopedConsentPrompterForTesting(
    BridgeConsentPrompter* prompter) {
  CHECK(!g_prompter_override);
  g_prompter_override = prompter;
}

ScopedConsentPrompterForTesting::~ScopedConsentPrompterForTesting() {
  g_prompter_override = nullptr;
}

BridgeConsentPrompter* GetConsentPrompterOverrideForTesting() {
  return g_prompter_override;
}

}  // namespace ai_chat::external_agent_bridge
