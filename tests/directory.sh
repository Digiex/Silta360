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
if echo "$LIST" | grep "^$COUNTED" | grep -q "hosting now, 2 players counted"; then :; else echo "FAIL: the count"; exit 1; fi
# Two hosts with a lobby of their own each for one title, and a third in its shared lobby: three rows in the list,
# and the two as that title's lobbies, the fullest first.
OWN=$(printf 'F0%06X' $(((RANDOM * 32768 + RANDOM) % 16777216)))
"$S/out/silta.exe" --host "$OWN" "Silta360 test $OWN" 2 QWERT hosting "First lobby" > /dev/null 2>&1
"$S/out/silta.exe" --host "$OWN" "Silta360 test $OWN" 3 HJKLM hosting "Second lobby" > /dev/null 2>&1
"$S/out/silta.exe" --host "$OWN" "Silta360 test $OWN" 1 > /dev/null 2>&1
sleep 2
LIST=$("$S/out/silta.exe" --games 6 tests 2> /dev/null)
echo "$LIST" | grep "^$OWN"
[ "$(echo "$LIST" | grep -c "^$OWN")" = 3 ] || { echo "FAIL: the rows of a title with lobbies of hosts' own"; exit 1; }
echo "$LIST" | grep "^$OWN" | grep -q "code QWERT named First lobby" || { echo "FAIL: a lobby's code and name"; exit 1; }
LOBBIES=$("$S/out/silta.exe" --lobbies "$OWN" 5 2> /dev/null | grep -A 12 ' lobbies$')
echo "$LOBBIES"
if [ "$(echo "$LOBBIES" | sed -n 1p)" = "2 lobbies" ] && echo "$LOBBIES" | sed -n 2p | grep -q "^HJKLM  Second lobby .* 3 players"; then echo "PASS"; else echo "FAIL: the lobbies of a title"; exit 1; fi
