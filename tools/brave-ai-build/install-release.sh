#!/bin/bash
# Installs the Release build as ~/Applications/Brave AI.app: a copy of the real
# bundle whose main executable is a small wrapper (profile dir, features,
# Widevine) that execs the real binary, signed with the Apple Development cert.
# The previous launcher bundle is kept in ~/.brave-ai/launcher-backup.
set -euo pipefail
SRC="/Users/dbaeka/brave-ai-build/src/out/Release_arm64/Brave Browser Development.app"
DST="$HOME/Applications/Brave AI.app"
IDENTITY="${BRAVE_AI_SIGN_IDENTITY:?set BRAVE_AI_SIGN_IDENTITY to a codesigning identity, e.g. \"Apple Development: you@example.com (TEAMID)\" (see: security find-identity -v -p codesigning)}"
[ -d "$SRC" ] || { echo "no release build at $SRC"; exit 1; }
if pgrep -f "Brave AI.app/Contents/MacOS" >/dev/null || pgrep -f "Brave Browser Development.app/Contents/MacOS" >/dev/null; then
  echo "Brave AI is running; quit it first"; exit 1
fi
mkdir -p "$HOME/.brave-ai/launcher-backup"
if [ -d "$DST" ] && [ -f "$DST/Contents/MacOS/brave-ai-launcher" ]; then
  rm -rf "$HOME/.brave-ai/launcher-backup/Brave AI.app"
  mv "$DST" "$HOME/.brave-ai/launcher-backup/Brave AI.app"
fi
rm -rf "$DST"
rsync -a "$SRC/" "$DST/"
cd "$DST/Contents/MacOS"
mv "Brave Browser Development" "Brave Browser Development.real"
cat > "Brave Browser Development" <<'WRAP'
#!/bin/bash
# Starts the real browser with its own profile directory and the AI browsing
# profile that hosts the bridge. Protected video: the Widevine module comes from
# a browser that keeps it current (Dia or Chrome), because this build cannot
# download one.
HERE="$(cd "$(dirname "$0")" && pwd)"
UD="$HOME/Library/Application Support/BraveAI"
if ! pgrep -f "Contents/MacOS/Brave Browser Development.real" >/dev/null; then
  best=""; best_ver=""
  for src in "$HOME/Library/Application Support/Dia/User Data/WidevineCdm" \
             "$HOME/Library/Application Support/Google/Chrome/WidevineCdm"; do
    for dir in "$src"/*/; do
      v=$(basename "$dir")
      [ -f "$dir/manifest.json" ] || continue
      if [ -z "$best_ver" ] || [ "$(printf '%s\n%s\n' "$best_ver" "$v" | sort -V | tail -1)" = "$v" ]; then
        best="$dir"; best_ver="$v"
      fi
    done
  done
  if [ -n "$best" ] && [ ! -d "$UD/WidevineCdm/$best_ver" ]; then
    rm -rf "$UD/WidevineCdm"; mkdir -p "$UD/WidevineCdm"
    cp -R "$best" "$UD/WidevineCdm/$best_ver"
  fi
  if [ -d "$UD/WidevineCdm" ] && [ -f "$UD/Local State" ]; then
    /usr/bin/python3 - "$UD/Local State" <<'PY'
import json, sys
p = sys.argv[1]
d = json.load(open(p))
if not d.setdefault('brave', {}).get('widevine_opted_in'):
    d['brave']['widevine_opted_in'] = True
    json.dump(d, open(p, 'w'))
PY
  fi
fi
if [ ! -f "$UD/ai_chat_agent_profile/Preferences" ]; then
  mkdir -p "$UD/ai_chat_agent_profile"
  echo '{"brave":{"ai_chat":{"external_agent_bridge":{"enabled":true}}}}' > "$UD/ai_chat_agent_profile/Preferences"
fi
exec "$HERE/Brave Browser Development.real" --user-data-dir="$UD" \
  --enable-features=AIChatAgentProfile,BraveAdblockDefaultPublicLists \
  --disable-features=GlicConfirmTabClose --no-first-run --no-default-browser-check "$@"
WRAP
chmod +x "Brave Browser Development"
cd "$DST"
codesign --force --deep --sign "$IDENTITY" --timestamp=none "$DST"
codesign --verify --deep --strict "$DST" && echo "signed and verified: $DST"
