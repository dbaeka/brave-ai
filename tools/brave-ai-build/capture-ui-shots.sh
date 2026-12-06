#!/bin/bash
# Writes /tmp/ui-shots-<mode>/ for each mode (default: light dark; pass rtl too
# if wanted). The spaces show the realistic pages in readme-pages/.
R="$(cd "$(dirname "$0")/../.." && pwd)"
export BRAVE_AI_SHOT_PAGES="$R/tools/brave-ai-build/readme-pages"
cd /Users/dbaeka/brave-ai-build/src
for mode in ${@:-light dark}; do
  rm -rf /tmp/ui-shots
  case $mode in dark) flag=--force-dark-mode;; rtl) flag=--force-ui-direction=rtl;; *) flag=;; esac
  out/Component_arm64/brave_browser_tests --gtest_also_run_disabled_tests --gtest_filter='AgentSpacesOverviewBrowserTest.DISABLED_CaptureScreens' $flag > /tmp/caps-$mode.log 2>&1
  rm -rf /tmp/ui-shots-$mode; mv /tmp/ui-shots /tmp/ui-shots-$mode 2>/dev/null
  echo "$mode: exit, $(ls /tmp/ui-shots-$mode 2>/dev/null | wc -l) shots"
done
