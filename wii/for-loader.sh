#!/bin/bash
# [new file] The stub and the agent as USB Loader GX RA takes them:
#   wii/for-loader.sh PATH/TO/usbloadergx-ra
# wiira_stub.bin is stub.bin; wiira_agent.bin is the agent's entry offset
# (4 bytes) and agent.bin. The loader's agent runs only when it is the one
# xeRAbora has, so run this whenever the agent changes.
set -e
cd "$(dirname "$0")"
to="$1/data/binary"
[ -d "$to" ] || { echo "no $to"; exit 1; }
make -s -C stub stub.bin; make -s -C agent agent.bin
cp stub/stub.bin "$to/wiira_stub.bin"
entry=$(powerpc-linux-gnu-nm agent/agent.elf | awk '$3 == "agent_frame" { print $1 }')
python3 - "$entry" agent/agent.bin "$to/wiira_agent.bin" <<'PY'
import sys
open(sys.argv[3], "wb").write((int(sys.argv[1], 16) - 0x935D1000).to_bytes(4, "big") + open(sys.argv[2], "rb").read())
PY
ls -l "$to"/wiira_*
