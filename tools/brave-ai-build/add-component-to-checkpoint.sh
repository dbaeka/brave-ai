#!/bin/bash
set -euo pipefail
C=$HOME/brave-ai-checkpoint
cd /Users/dbaeka/brave-ai-build/src/out
tar -cf - Component_arm64 | zstd -T0 -3 -q -o "$C/component-out.tar.zst"
cd "$C"
zstd -t component-out.tar.zst
# Drive kept failing to finalise one 14 GB upload, so ship it in 2 GiB parts.
mkdir -p parts
split -b 2g -d -a 2 component-out.tar.zst parts/component-out.tar.zst.part-
(cd parts && shasum -a 256 component-out.tar.zst.part-* > SHA256SUMS-parts)
rm component-out.tar.zst
shasum -a 256 *.zst > SHA256SUMS
ls -la parts
echo "COMPONENT-DONE (upload with: rclone copy $C/parts gdrive:brave-ai-checkpoint/component-parts)"
