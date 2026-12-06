// Copyright (c) 2026 The Brave Authors. All rights reserved.
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this file,
// You can obtain one at https://mozilla.org/MPL/2.0/.

#ifndef BRAVE_BROWSER_AI_CHAT_EXTERNAL_AGENT_BRIDGE_BRIDGE_CONSENT_H_
#define BRAVE_BROWSER_AI_CHAT_EXTERNAL_AGENT_BRIDGE_BRIDGE_CONSENT_H_

#include <memory>
#include <string>

#include "base/functional/callback.h"

class Profile;

namespace ai_chat::external_agent_bridge {

// What the user is being asked.
enum class ConsentKind {
  // Whether the external program may open spaces at all. Allowing it is
  // remembered for the program, not the site, until the user revokes it.
  kApp,
  // The program is already allowed, but the user asked to be asked every time
  // for this site: allows this one space only.
  kSite,
};

// Asks the user whether an external client may control a task on an origin.
// Nothing is ever approved without the user having said yes at least once for
// the program, and always for sites they marked "always ask".
class BridgeConsentPrompter {
 public:
  using Callback = base::OnceCallback<void(bool allow)>;

  virtual ~BridgeConsentPrompter() = default;

  // Shows the prompt. `callback` runs at most once: true only when the user
  // clicks Allow; closing, Escape or dismissal answer false. Returns a closure
  // that dismisses the prompt (answering false); safe to run after the prompt
  // was answered.
  // `profile_label` names the isolated AI browsing profile the space will open
  // in, so the user sees which session the client is asking for.
  virtual base::OnceClosure Prompt(Profile* profile,
                                   ConsentKind kind,
                                   std::string client_name,
                                   std::string origin,
                                   std::string task_name,
                                   std::string profile_label,
                                   Callback callback) = 0;
};

// The real prompt: a browser-modal dialog on the user's window, with Deny as
// the default button.
std::unique_ptr<BridgeConsentPrompter> CreateBridgeConsentPrompter();

// For tests only: replaces the prompter for the lifetime of the object.
class ScopedConsentPrompterForTesting {
 public:
  explicit ScopedConsentPrompterForTesting(BridgeConsentPrompter* prompter);
  ~ScopedConsentPrompterForTesting();
};

// Null unless a test installed one.
BridgeConsentPrompter* GetConsentPrompterOverrideForTesting();

}  // namespace ai_chat::external_agent_bridge

#endif  // BRAVE_BROWSER_AI_CHAT_EXTERNAL_AGENT_BRIDGE_BRIDGE_CONSENT_H_
