#!/bin/bash
set -euo pipefail
T=/Users/dbaeka/brave-ai-build/src
R="/Volumes/Personal Vault/Projects/personal-workspace/projects/reference/brave-core"
C=$HOME/brave-ai-checkpoint
rm -rf "$C"; mkdir -p "$C/scripts"
cp "$R"/tools/brave-ai-build/*.sh "$C/scripts/"
cd "$T/out"
tar -cf - Release_arm64 | zstd -T0 -3 -q -o "$C/release-out.tar.zst"
cd "$HOME/Applications"
tar -cf - "Brave AI.app" | zstd -T0 -3 -q -o "$C/brave-ai-app.tar.zst"
{
  echo "created: $(date -u +%FT%TZ)"
  echo "brave-core commit: $(git -C "$R" rev-parse HEAD)"
  echo "brave-core remote: $(git -C "$R" remote get-url origin)"
  echo "chromium ref: $(python3 -c "import json;print(json.load(open('/Users/dbaeka/brave-ai-build/.brave_latest_successful_sync.json'))['chromiumRef'])")"
  echo "xcode: $(xcodebuild -version | tr '\n' ' ')"
  echo "node: $(PATH=/Users/dbaeka/.nvm/versions/node/v26.13.1/bin:$PATH node -v)"
  echo "macos: $(sw_vers -productVersion) $(uname -m)"
  echo "build tree path (keep identical): $T"
  echo "--- args.gn (Release_arm64)"; cat "$T/out/Release_arm64/args.gn"
  echo "--- uncommitted in brave-core at checkpoint"; git -C "$R" status --porcelain
} > "$C/manifest.txt"
git -C "$R" diff > "$C/uncommitted-brave-core.diff" || true
cp "$T/../.gclient" "$C/gclient"
cd "$C"; shasum -a 256 *.zst > SHA256SUMS
du -sh "$C"/* | tee "$C/sizes.txt"
echo CHECKPOINT-DONE
