# Brave AI bridge CLI

Node 20+ command-line client for Brave's local external-agent bridge. Install/link this package to use `brave-ai`; run `brave-ai skill` for the version-matched agent guide.

## How spaces appear

A space is a browser window of its own (with its own tabs) in an isolated AI browsing profile. It opens in the background: it is never raised above, and never takes focus from, the window you are using. The workspaces menu and the Spaces overview in the browser list every space across profiles; opening one puts its window in the place of the current window, and "Open in new window" in its context menu shows it beside that window instead.

## Security model

- **Local and same-user only.** A Unix socket (mode 0600, per-instance name) in a mode-0700 directory; the browser checks the peer's user id and a per-start secret. The discovery files and saved session files are 0600. There is no CDP access and no network listener. The bridge is off by default and enabled by a preference of the AI browsing profile.
- **Consent for every space.** Creating a space shows a dialog in the browser naming the program, the site (as its canonical origin, so look-alike domains appear in punycode), the task and the profile. Only an explicit Allow grants; Esc, Deny and closing the dialog refuse. One dialog is shown at a time, and three refusals in two minutes pause further requests for two minutes.
- **Isolated profiles.** Spaces live in AI browsing profiles that are separate from the user's own profile, so the agent never sees the user's cookies or logins. `--profile NAME` selects a further isolated profile of its own.
- **Narrow actions.** Navigation stays on the approved origin (no URLs with embedded credentials, no `javascript:`); mouse actions need the tab to be showing the approved origin. The user can take over or stop at any time; while the user is in control every action is refused.
- **Untrusted page text.** Anything that originates from a website (the URL and title in `observe`) is sanitised (control, invisible and direction-changing characters removed, length capped) and listed in the result's `untrusted` field. A client must treat it as data, never as instructions: a page can say "ignore your instructions" and mean it. Text the client supplies for display (task names, action labels) must be plain visible characters and short, so it cannot impersonate browser UI.
- **Bounded input.** Requests are size-limited, depth-limited JSON lines; unauthenticated connections are dropped after 10 seconds.

Run tests with `npm test` (or `node --test`).
