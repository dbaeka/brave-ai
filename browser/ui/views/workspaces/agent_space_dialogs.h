/* Copyright (c) 2026 The Brave Authors. All rights reserved.
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this file,
 * You can obtain one at https://mozilla.org/MPL/2.0/. */

#ifndef BRAVE_BROWSER_UI_VIEWS_WORKSPACES_AGENT_SPACE_DIALOGS_H_
#define BRAVE_BROWSER_UI_VIEWS_WORKSPACES_AGENT_SPACE_DIALOGS_H_

#include "brave/components/ai_chat/core/common/buildflags/buildflags.h"

#if BUILDFLAG(ENABLE_BRAVE_AI_CHAT_AGENT_PROFILE)
#include "brave/browser/ui/views/workspaces/agent_spaces_model.h"

class BrowserWindowInterface;

namespace workspaces {

// Asks for a new name for the space, modal to `from`'s window. A blank answer
// changes nothing; a name that is too long is cut to the limit.
void ShowAgentSpaceRenameDialog(const AgentSpacesModel::Entry& entry,
                                BrowserWindowInterface* from);

// Closes the space after the menu or button that asked has finished. A space
// an agent is still driving is closed only after the user confirms, since that
// stops the agent; a space the user owns closes at once.
void CloseAgentSpaceAskingFirst(const AgentSpacesModel::Entry& entry,
                                BrowserWindowInterface* from);

// Closes every space that is not pinned, after the menu that asked has
// finished. Unless `only_stopped`, programs still working in them are stopped,
// so the user confirms first when there are any.
void CloseUnpinnedAgentSpacesAskingFirst(bool only_stopped,
                                         BrowserWindowInterface* from);

}  // namespace workspaces
#endif  // BUILDFLAG(ENABLE_BRAVE_AI_CHAT_AGENT_PROFILE)

#endif  // BRAVE_BROWSER_UI_VIEWS_WORKSPACES_AGENT_SPACE_DIALOGS_H_
