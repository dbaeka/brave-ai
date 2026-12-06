#!/bin/bash
set -euo pipefail
C=$HOME/brave-ai-checkpoint
cd /Users/dbaeka/brave-ai-build/src/out
tar -cf - Component_arm64 | zstd -T0 -3 -q -o "$C/component-out.tar.zst"
cd "$C"
zstd -t component-out.tar.zst
shasum -a 256 *.zst > SHA256SUMS
ls -la component-out.tar.zst
echo COMPONENT-DONE
