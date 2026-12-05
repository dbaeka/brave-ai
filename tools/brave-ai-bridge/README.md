# Brave AI bridge CLI

Node 20+ command-line client for Brave's local external-agent bridge. Install/link this package to use `brave-ai`; run `brave-ai skill` for the version-matched agent guide.

Security: communication is same-user local Unix-socket only. The discovery secret and saved session files are stored with mode 0600 in a mode-0700 directory. There is no CDP access. Creating a space requires consent in the browser.

Run tests with `npm test` (or `node --test`).
