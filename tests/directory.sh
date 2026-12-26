#!/bin/bash
# Publishes an entry in the public directory of hosted games with this project's own code (out/silta.exe, see
# build_pc.sh), then reads the directory back from a new process: the relays must have kept the entry. The title
# is a made-up one and its name has a character outside ASCII in it. It uses the real relays, so it needs the
# internet, and the entry stays on them for three days:
#   bash tests/directory.sh
S=$(cd "$(dirname "$0")/.." && pwd)
TITLE=$(printf 'F%07X' $(((RANDOM * 32768 + RANDOM) % 268435456)))
"$S/out/silta.exe" --host "$TITLE" "Silta360 test™ $TITLE" 2 > /dev/null 2>&1 || { echo "FAIL: nothing was published"; exit 1; }
sleep 2
LIST=$("$S/out/silta.exe" --games 6 2> /dev/null)
echo "$LIST" | grep "^$TITLE"
if echo "$LIST" | grep "^$TITLE" | grep -q "test™ $TITLE .*hosting now, 2 players"; then echo "PASS"; else echo "FAIL"; exit 1; fi
