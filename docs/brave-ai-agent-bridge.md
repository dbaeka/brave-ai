# Brave AI agent spaces and bridge

Brave AI lets an external coding agent drive a browser the user can watch and take over. The agent works in **spaces**: browser windows with their own tabs, in isolated AI browsing profiles. A local, authenticated bridge and the `brave-ai` CLI connect the agent to them. This document describes what is built, how it is wired, and its limits. User-facing behaviour and the security model are in `tools/brave-ai-bridge/README.md`; the agent-facing guide is `tools/brave-ai-bridge/guide/GUIDE.md` and the skill is `tools/brave-ai-bridge/skill/SKILL.md`.

## Pieces

| Piece | Where | Role |
| --- | --- | --- |
| Task registry | `browser/ai_chat/external_agent_task_registry.{h,cc}` | One `ExternalAgentTaskRegistry` per agent profile. Owns spaces and their tabs, Actor tasks, who has control (agent or user), pinning, end reasons (stopped, finished, disconnected), typing, scrolling and screenshots. |
| Bridge | `browser/ai_chat/external_agent_bridge/` | Unix-socket server, protocol parsing, per-program consent, prefs, service and factory. |
| CLI and run API | `tools/brave-ai-bridge/` | `bin/brave-ai.mjs`, `src/run.mjs` (scripted use), session store, `wait`; version-matched guide and skill. |
| Spaces UI | `browser/ui/views/workspaces/agent_*` | Spaces button and badge, Spaces menu, overview pane, cards and context menu, Access menu, new-space menu, consent and close dialogs, overlay on a space under agent control. |
| AI profiles | `browser/ai_chat/ai_chat_agent_profile_*`, `components/constants/ai_chat_agent_profile.h` | The default `ai_chat_agent_profile` and named `ai_chat_agent_profile_<slug>` profiles; feature `AIChatAgentProfile`. |

New agent code does not depend on `Browser` or `chrome/browser/ui:ui`; the views layer talks to the registry through `agent_spaces_model`.

## Bridge protocol

JSON lines over a same-user Unix socket (mode 0600, per-start secret, peer uid checked). Methods: `hello`, `space.create`, `space.status`, `space.navigate`, `space.observe`, `space.read`, `space.click` (and move), `space.type`, `space.scroll`, `space.screenshot`, `space.handover`, `space.finish`, plus tab creation. There is no CDP endpoint, no JavaScript evaluation, and no key input other than Enter.

- **Consent.** The first `space.create` from a program shows an "Allow program" dialog in the user's window. The grant is per program and revocable from the overview's Access menu, which also ends that program's running spaces. Sites marked "ask every time" prompt on each request.
- **Control.** While the user is in control every action is refused. Handover (`space.handover --wait`) marks the space "Needs you" and blocks until the user presses Return, which is refused only while a navigation is waiting for its response.
- **Screenshots** are PNGs written to `~/.brave-ai/shots` (mode 0600, newest 20 kept) and returned by path, because a client frame is capped at 64 KB.
- **Untrusted text.** Page-derived strings are sanitised and listed in an `untrusted` field.

## Spaces behaviour

- A space is hidden until opened; opening it swaps its window in for the current one ("Back to my window" restores), or "Open in new window" shows it beside.
- **New space** (overview "+" card or the new-space menu) creates a user-owned space in a chosen AI profile; it keeps all its tabs through a window anchor on the registry's tasks.
- **Pin** keeps a space across restarts: pinned spaces are stored in `brave.ai_chat.agent_pinned_spaces` and restored a few seconds after the agent profile loads, deduplicated by name. "Close all" and "close finished" skip pinned spaces and confirm first when an agent is still running.
- **Status wording** distinguishes stopped, finished and disconnected programs.
- **Access menu** holds bridge on/off, overlay glow, dots and overlay colour presets.
- Shortcuts: Alt+S opens the Spaces menu, Alt+Shift+S the overview (checked only by compilation, not by a test).
- Agent profiles never restore a last session.

## A build without Brave's services key

The everyday build (`out/Release_arm64`, see the `brave-ai-build-test-loop` skill) removes services that need a Brave services key or Brave's servers and repoints the rest:

- Compiled out: Rewards, Ads, Wallet, News, Talk, VPN, Tor, PSST, the stats updater, local AI models.
- Components update from Google's update server (`updater_prod_endpoint`, `updater_dev_endpoint` gn args); extensions come from the Chrome Web Store (`webstore_update_endpoint`, buildflag `WEBSTORE_UPDATE_ENDPOINT`).
- No empty services-key header is sent (`browser/net/brave_service_key_network_delegate_helper.cc`).
- Public ad-block lists (EasyList, EasyPrivacy, uBlock filters, badware, unbreak, quick-fixes) are subscribed once when feature `BraveAdblockDefaultPublicLists` is on; guarded by `brave.ad_block.default_lists_seeded`. The list downloader is looked up on the first loaded user profile when the initial "Default" profile is not loaded.
- Protected video: Brave's Widevine component needs the key, so the launcher copies the module from Dia or Chrome. Playback works at standard definition; HD needs a Widevine host signature this build cannot obtain.

Install on macOS: copy the release bundle to `~/Applications/Brave AI.app`, replace its main executable with a small wrapper (user data directory, feature flags, Widevine seeding) that runs the real binary, and sign the bundle with an Apple Development certificate. The install script is local and not part of this repo. After a re-sign macOS asks once to allow the browser's "Safe Storage" Keychain entry; until it is allowed, page loads hang.

## Limits

- Sync is unchanged and Wallet is compiled out rather than rewritten.
- The iCloud Passwords extension and direct passkeys do not work: Apple's helper and platform authenticator accept only allow-listed browser identities. Phone-based (hybrid) passkey sign-in is the available route.
- Richer import from other Chromium browsers (cookies, sessions, tabs, profiles) is not built; see issue #1.

## Tests

- `out/Component_arm64/brave_browser_tests --gtest_filter='BridgeBrowserTest.*:BridgeRealConsentBrowserTest.*:AgentSpacesOverviewBrowserTest.*:AIChatAgentProfileBrowserTest.*'`
- `cd tools/brave-ai-bridge && node --test`
- `AgentSpacesOverviewBrowserTest.DISABLED_CaptureScreens` writes design-review screenshots to `/tmp/ui-shots` (run with `--gtest_also_run_disabled_tests`).
