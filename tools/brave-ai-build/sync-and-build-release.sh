#!/bin/bash
R="/Volumes/Personal Vault/Projects/personal-workspace/projects/reference/brave-core"
T=/Users/dbaeka/brave-ai-build/src
export PATH=/Users/dbaeka/.nvm/versions/node/v26.13.1/bin:$PATH PYTHONPATH=$T/brave/script
unset GOROOT
rsync -a --exclude='.git' --exclude='out/' --exclude='node_modules/' "$R/" "$T/brave/"
cd $T
buildtools/mac/gn gen out/Release_arm64 > /tmp/rel2.log 2>&1 || { echo "gn gen failed" >> /tmp/rel2.log; exit 1; }
third_party/siso/cipd/siso ninja -k 0 -local_jobs 6 -C out/Release_arm64 brave >> /tmp/rel2.log 2>&1
echo "siso exit $?" >> /tmp/rel2.log
tail -3 /tmp/rel2.log
