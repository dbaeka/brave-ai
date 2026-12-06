<p align="center">
  <img src="./docs/images/brave-ai-banner.svg" alt="Brave AI: spaces your coding agents work in. Windows you can watch, take over and trust." width="100%">
</p>

<p align="center">
  <img alt="macOS" src="https://img.shields.io/badge/macOS-arm64-1f1f23?logo=apple&logoColor=white">
  <img alt="Chromium 159" src="https://img.shields.io/badge/Chromium-159-1f1f23?logo=googlechrome&logoColor=white">
  <img alt="License MPL-2.0" src="https://img.shields.io/badge/license-MPL--2.0-ff3d8b">
  <img alt="Based on Brave Core" src="https://img.shields.io/badge/based%20on-Brave%20Core-ff8a3d">
</p>

**Brave AI** is a fork of [Brave Core](https://github.com/brave/brave-core) that turns the browser into a workplace for coding agents. Claude Code, Codex, OpenCode or any other agent opens a **space**: a real browser window, with its own tabs, in an isolated profile. It works in the background while you keep using your own window. When a page needs *you* (a login, a CAPTCHA, a payment) the agent hands the space over, you do it, and the agent carries on.

<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="./docs/images/agent-spaces/overview-dark.webp">
    <img src="./docs/images/agent-spaces/overview-light.webp" alt="The Agent spaces overview: a grid of live page previews for running, waiting and finished spaces, each with Return to agent and Stop actions" width="94%">
  </picture>
</p>

## Why it exists

Driving a browser from an agent usually means a remote-debugging port on your own profile, or a headless browser that cannot log in to anything. Both are a poor trade. Brave AI puts the control surface inside the browser instead:

- **You can see it.** Every space is an ordinary window, one click away.
- **You stay in charge.** Take over at any moment; while you hold the wheel every agent action is refused.
- **It cannot reach your stuff.** Spaces live in separate AI profiles. The agent never sees your cookies, history or saved logins.
- **Nothing happens without consent.** A program must be allowed by you before it can open a single space.

## What you get

| | |
| --- | --- |
| **Agent spaces** | One window per task, in an isolated profile. A numbered badge on the Spaces button shows how many are running and turns to a warning colour when one needs you. |
| **Overview** | A grid of every space across profiles with live previews. Pin, rename, stop, close, or open one in place of your window or beside it. |
| **Take over / Return** | Take the wheel from the card, the menu or the floating bar; press Return to give it back. Return is refused only while a page is still waiting for its response, so a login that redirects between sites is not cut short. |
| **Handover for logins** | `brave-ai handover` marks a space "Needs you", blocks the agent, and resumes the moment you press Return. The agent never asks for a password. |
| **New spaces of your own** | A "+" card makes a space for yourself in any AI profile. Spaces keep all their tabs. |
| **Pinned spaces** | Pinned spaces survive a restart and are exempt from "Close all". Closing a space an agent is driving asks first. |
| **Per-program consent** | An "Allow program" prompt names the program, profile and first site. Revoke it any time from Access, which also ends that program's spaces. |
| **A CLI and an agent skill** | `brave-ai` talks to the browser over a local socket. A version-matched skill teaches agents the whole loop. |
| **Type, scroll, screenshot** | Beyond navigate, read and click: plain-text typing, scrolling and PNG screenshots saved privately and returned by path. |

<table>
  <tr>
    <td width="50%">
      <picture>
        <source media="(prefers-color-scheme: dark)" srcset="./docs/images/agent-spaces/agent-in-control-dark.webp">
        <img src="./docs/images/agent-spaces/agent-in-control-light.webp" alt="A space under agent control: the page glows and a floating bar shows the task with Take over and Stop">
      </picture>
    </td>
    <td width="50%">
      <picture>
        <source media="(prefers-color-scheme: dark)" srcset="./docs/images/agent-spaces/needs-you-dark.webp">
        <img src="./docs/images/agent-spaces/needs-you-light.webp" alt="A sign-in page in a space; the floating bar reads Needs you: Log in to Ledgerly, then press Return, with Return to agent and Stop">
      </picture>
    </td>
  </tr>
  <tr>
    <td align="center"><sub><b>Agent in control.</b> A soft glow marks the page; the bar shows the task and keeps Take over and Stop within reach.</sub></td>
    <td align="center"><sub><b>Needs you.</b> A login only you can finish is called out here, in the menu and on the badge.</sub></td>
  </tr>
</table>

<table>
  <tr>
    <td width="46%">
      <picture>
        <source media="(prefers-color-scheme: dark)" srcset="./docs/images/agent-spaces/spaces-menu-dark.webp">
        <img src="./docs/images/agent-spaces/spaces-menu-light.webp" alt="The Spaces menu listing spaces with Take over, Return to agent and Stop buttons">
      </picture>
    </td>
    <td valign="middle">
      <h4>The Spaces menu</h4>
      Every window has a <b>Spaces</b> button with a badge counting running spaces. The menu lists every space across profiles, who has control, and what each needs from you, with the action one click away: <b>Take over</b>, <b>Return to agent</b> or <b>Stop</b>.<br><br>
      Open a space in place of your window (your own is put away; <i>Back to my window</i> restores it) or beside it with <i>Open in new window</i>. Shortcuts: <kbd>Alt</kbd>+<kbd>S</kbd> opens this menu, <kbd>Alt</kbd>+<kbd>Shift</kbd>+<kbd>S</kbd> the overview.
    </td>
  </tr>
</table>

## How it works

```mermaid
flowchart LR
  A["Coding agent<br/>Claude Code · Codex · OpenCode"] -- "brave-ai CLI / skill" --> S[("Unix socket<br/>same user · mode 0600")]
  S --> B["Bridge server<br/>peer check · secret · consent"]
  B --> R["ExternalAgentTaskRegistry<br/>spaces · tabs · who has control"]
  R --> W["Spaces<br/>windows in isolated AI profiles"]
  R --> T["Actor tools<br/>navigate · click · type · scroll"]
  U(("You")) -- "Spaces UI: watch · take over · return · stop" --> R
```

There is no CDP endpoint and no network listener. Requests are size-limited JSON lines; unauthenticated connections are dropped after ten seconds. Text that comes from a website (titles, page text, links) is sanitised and handed back in an `untrusted` field, so a client treats it as data, never as instructions. There is no JavaScript evaluation and no key input other than Enter.

## Use it from an agent

```bash
brave-ai hello                                   # protocol check
brave-ai space create --name research --origin https://example.com
brave-ai tab create --task 1
brave-ai read --task 1 --tab 7                   # text and links, flagged untrusted
brave-ai type --task 1 --tab 7 --x 320 --y 180 --text "laptops" --enter true
brave-ai screenshot --task 1 --tab 7             # prints a path under ~/.brave-ai/shots
brave-ai handover --task 1 --reason "Log in to example.com" --wait 600
brave-ai finish --task 1                         # the space stays open for you
```

Agents should run `brave-ai skill` and follow the guide it prints. Everything lives in [`tools/brave-ai-bridge`](./tools/brave-ai-bridge) (CLI, guide, skill, tests).

## What this adds over Brave

| Area | Brave Core | Brave AI |
| --- | --- | --- |
| Agent access | An in-browser assistant drives pages inside its own conversation | An authenticated local bridge, a CLI and a skill so **external** agents can drive pages |
| Isolation | Containers and one AI agent profile | Named, isolated AI profiles per program; per-site approval |
| Human control | Pause and resume inside a conversation | Explicit handover, take over, return, stop; every action refused while you drive |
| Windows | Workspaces: saved sets of tabs | Spaces: live agent windows with a badge, menu, overview grid, pinning and bulk close |
| Actions | Navigate, click, observe | Plus typing, scrolling and screenshots, still without JavaScript evaluation |
| Everyday build | Needs a Brave services key for many features | Runs without one; see below |

## An everyday build without a Brave services key

The release configuration is meant to be a browser you can live in. Services that need a Brave key or Brave's servers are compiled out, and the rest is repointed:

| Compiled out | Repointed |
| --- | --- |
| Rewards, Ads, Wallet, News, Talk, VPN, Tor, PSST, the stats updater, local AI models | Component updates come from Google's update server, extensions from the Chrome Web Store |
| | EasyList, EasyPrivacy and the uBlock filter lists are subscribed once on first run (feature `BraveAdblockDefaultPublicLists`) |
| | No empty services-key header is ever sent |

Protected video works because the launcher copies the Widevine module from Dia or Chrome, at standard definition (see Known limits).

## Build, install, restore

```bash
# build and install the everyday browser (macOS, Apple Silicon)
tools/brave-ai-build/sync-and-build-release.sh
BRAVE_AI_SIGN_IDENTITY="Apple Development: you@example.com (TEAMID)" \
  tools/brave-ai-build/install-release.sh        # installs ~/Applications/Brave AI.app
```

A full Chromium build is hours of compiling. A compressed checkpoint of the finished builds lives on Google Drive so the build tree can be deleted and restored later: see [`docs/brave-ai-build-checkpoint.md`](./docs/brave-ai-build-checkpoint.md). For first-time setup (Xcode, depot_tools, `pnpm run init`) follow the upstream [macOS development environment](https://github.com/brave/brave-browser/wiki/macOS-Development-Environment) guide; brave-core must live at `src/brave` in a path without spaces.

Tests:

```bash
out/Component_arm64/brave_browser_tests \
  --gtest_filter='BridgeBrowserTest.*:BridgeRealConsentBrowserTest.*:AgentSpacesOverviewBrowserTest.*:AIChatAgentProfileBrowserTest.*'
cd tools/brave-ai-bridge && node --test
```

## Known limits

- **HD streaming.** Prime Video plays in standard definition. Dia, which gets HD, ships a Widevine host signature file this build lacks and cannot obtain (Widevine issues them to licensed browser vendors); that is the likely cause, not a confirmed one.
- **iCloud Passwords and passkeys on the Mac.** Apple's helper and platform authenticator accept only allow-listed browser identities. Phone-based (hybrid) passkey sign-in is the route that works.
- **Import from other browsers** (cookies, sessions, tabs, profiles) is planned, not built: [issue #1](https://github.com/dbaeka/brave-core/issues/1).
- macOS on Apple Silicon only. There is no Windows or Linux transport.

## Where things live

| Path | What |
| --- | --- |
| `browser/ai_chat/external_agent_task_registry.*` | Spaces, tabs, control, pinning, type, scroll, screenshot |
| `browser/ai_chat/external_agent_bridge/` | Socket server, protocol, consent, prefs |
| `browser/ui/views/workspaces/agent_*` | Spaces button, menu, overview, cards, dialogs, overlay |
| `tools/brave-ai-bridge/` | `brave-ai` CLI, run API, agent guide and skill, tests |
| `tools/brave-ai-build/` | Build, install, capture and checkpoint scripts |
| `docs/brave-ai-agent-bridge.md` | Design and behaviour in depth |

## Upstream and license

Brave AI tracks [brave/brave-core](https://github.com/brave/brave-core) and Chromium, and keeps their licenses. Source files are under the [Mozilla Public License 2.0](./LICENSE); new files carry the same header. "Brave" and its logo are trademarks of Brave Software. This fork is independent and unofficial. Upstream contribution and security policies are in [CONTRIBUTING.md](./CONTRIBUTING.md) and [SECURITY.md](./SECURITY.md).
