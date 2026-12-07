# Build checkpoint: get it back instead of rebuilding

A Chromium build is hours of compiling. This fork keeps a compressed checkpoint of the finished builds on Google Drive, so the 100+ GB build tree can be deleted from the Mac and restored later, recompiling only what changed.

## What is in it

Folder `brave-ai-checkpoint` in the owner's Google Drive (the account `dbaeka` signed in to `rclone` with):

| File | What it is |
| --- | --- |
| `release-out.tar.zst` | `out/Release_arm64`: the everyday build's objects plus siso's state (about 2.5 GB compressed). |
| `component-parts/component-out.tar.zst.part-NN` | `out/Component_arm64`, the test/dev build used for `brave_browser_tests`: one 14 GB archive split into 2 GiB parts, because Drive's finalisation of a single 14 GB upload kept failing. `SHA256SUMS-parts` is in the same folder. |
| `brave-ai-app.tar.zst` | The signed `Brave AI.app` exactly as installed (no profile data). |
| `manifest.txt` | brave-core commit, Chromium ref, Xcode/node/macOS versions, the release `args.gn`. |
| `uncommitted-brave-core.diff` | brave-core changes that were not in git when the checkpoint was made. |
| `gclient` | The `.gclient` used for the sync. |
| `scripts/` | The scripts in `tools/brave-ai-build/` at checkpoint time. |
| `SHA256SUMS` | Checksums of the `.zst` files. |

Not included: the Chromium sources (re-fetched by the sync), the browser profile in `~/Library/Application Support/BraveAI`, and signing certificates.

## Download it

```bash
brew install rclone
rclone config create gdrive drive scope=drive.file   # one-time browser sign-in
rclone copy gdrive:brave-ai-checkpoint ~/brave-ai-checkpoint --progress
cd ~/brave-ai-checkpoint && shasum -a 256 -c SHA256SUMS
```

`drive.file` lets rclone see only what it uploaded itself, so the sign-in must be to the account that owns the folder and the folder must have been uploaded by rclone. Without rclone, download the folder from Drive in a browser instead.

## Restore

1. **Same layout.** The build tree must be at `/Users/dbaeka/brave-ai-build/src` (a path without spaces, brave-core at `src/brave`), with the Xcode and node versions in `manifest.txt`. The recorded build paths are relative; nothing here has been test-restored at a different location.
2. **Sources.** Clone `https://github.com/dbaeka/brave-ai` (this repo; formerly `brave-core`) at the commit in `manifest.txt` into `src/brave`, then run `pnpm run init` (or `gclient sync`) so Chromium is checked out at the ref in `manifest.txt` and Brave's patches are applied. Use the `gclient` file from the checkpoint if init does not create one.
3. **Builds.** From `/Users/dbaeka/brave-ai-build/src/out`:
   ```bash
   zstd -dc ~/brave-ai-checkpoint/release-out.tar.zst | tar -xf -
   # only if you need tests (checks the parts first, then streams them)
   (cd ~/brave-ai-checkpoint/component-parts && shasum -a 256 -c SHA256SUMS-parts)
   cat ~/brave-ai-checkpoint/component-parts/component-out.tar.zst.part-* | zstd -dc | tar -xf -
   ```
4. **Rebuild** (only changed files recompile): `tools/brave-ai-build/sync-and-build-release.sh`. If gn reports changed arguments, run `buildtools/mac/gn gen out/Release_arm64` first.
5. **Install**: quit the running browser, then `BRAVE_AI_SIGN_IDENTITY="Apple Development: you@example.com (TEAMID)" tools/brave-ai-build/install-release.sh`. Or unpack `brave-ai-app.tar.zst` into `~/Applications` to get the exact app from the checkpoint.

## Make a new checkpoint

```bash
tools/brave-ai-build/make-checkpoint.sh                 # release build, app, manifest, scripts
tools/brave-ai-build/add-component-to-checkpoint.sh     # adds the component build
rclone copy ~/brave-ai-checkpoint gdrive:brave-ai-checkpoint --exclude 'parts/**' --progress
rclone copy ~/brave-ai-checkpoint/parts gdrive:brave-ai-checkpoint/component-parts --progress
rclone check ~/brave-ai-checkpoint/parts gdrive:brave-ai-checkpoint/component-parts --one-way
```

rclone's shared Google client is rate limited for everyone. If uploads fail with `rateLimitExceeded`, create your own OAuth client ID (<https://rclone.org/drive/#making-your-own-client-id>) and add `client_id`/`client_secret` to the `gdrive` remote.

`make-checkpoint.sh` recreates `~/brave-ai-checkpoint` from scratch, so run the component script afterwards. Do not build or run tests in `out/` while an archive is being written.
