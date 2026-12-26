#!/bin/bash
# Publishes an entry in the public directory of hosted games with this project's own code (out/silta.exe, see
# build_pc.sh), then reads the directory back from a new process: the relays must have kept the entry. The titles
# are made-up ones from the range kept for tests (F0......), which is not listed unless asked for, and one name has
# a character outside ASCII in it. It uses the real relays, so it needs the
# internet, and the entry stays on them for three days:
#   bash tests/directory.sh
S=$(cd "$(dirname "$0")/.." && pwd)
TITLE=$(printf 'F0%06X' $(((RANDOM * 32768 + RANDOM) % 16777216)))
LATER=$(printf 'F0%06X' $(((RANDOM * 32768 + RANDOM) % 16777216)))
"$S/out/silta.exe" --host "$TITLE" "Silta360 test™ $TITLE" 2 > /dev/null 2>&1 || { echo "FAIL: nothing was published"; exit 1; }
sleep 2
# A title that stopped being hosted later still comes after one that is hosted now.
"$S/out/silta.exe" --host "$LATER" "Silta360 test $LATER" 1 1 ended > /dev/null 2>&1
sleep 2
LIST=$("$S/out/silta.exe" --games 6 tests 2> /dev/null)
echo "$LIST" | grep "^$TITLE"
if echo "$LIST" | grep "^$TITLE" | grep -q "test™ $TITLE .*hosting now, 2 players"; then :; else echo "FAIL: the entry is not as published"; exit 1; fi
FIRST=$(echo "$LIST" | grep -n "^$TITLE" | cut -d: -f1); SECOND=$(echo "$LIST" | grep -n "^$LATER" | cut -d: -f1)
if [ -n "$SECOND" ] && [ "$FIRST" -lt "$SECOND" ]; then :; else echo "FAIL: the order"; exit 1; fi
# The players of the first titles are counted in their lobbies: an entry that claims five, with two members there.
COUNTED=$(printf 'F0%06X' $(((RANDOM * 32768 + RANDOM) % 16777216)))
"$S/out/silta.exe" --host "$COUNTED" "Silta360 test $COUNTED" 5 > /dev/null 2>&1
for n in 1 2; do "$S/out/silta.exe" "Silta360 lobby $COUNTED" - 40 > /dev/null 2>&1 & done
sleep 8
LIST=$("$S/out/silta.exe" --games 20 tests 2> /dev/null)
wait
echo "$LIST" | grep "^$COUNTED"
if echo "$LIST" | grep "^$COUNTED" | grep -q "hosting now, 2 players counted"; then echo "PASS"; else echo "FAIL: the count"; exit 1; fi
