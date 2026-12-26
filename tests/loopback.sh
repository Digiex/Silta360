#!/bin/bash
# Three members made of this project's own room code (out/silta.exe, see build_pc.sh) join a room with a name made
# up for the run and must all connect to each other and be told each other's names (two messages each).
# It uses the real relays and STUN server, so it needs the
# internet. Run it after any change to the room code:
#   bash tests/loopback.sh [SECONDS]
# SILTA_ROOTS names a file of root certificates; without one the relays are not verified.
S=$(cd "$(dirname "$0")/.." && pwd)
WAIT=${1:-45}
T=$(mktemp -d)
ROOM="silta-test-$RANDOM$RANDOM$RANDOM"
for n in 1 2 3; do
	SILTA_NAME="Test Member 0$n" SILTA_LOG="$T/$n.log" "$S/out/silta.exe" "$ROOM" - "$WAIT" > /dev/null 2>&1 &
done
wait
failed=0
for n in 1 2 3; do
	peers=$(grep -c "room: connected to peer" "$T/$n.log")
	names=$(grep -c "room: a peer told its name" "$T/$n.log")
	echo "member $n connected to $peers of 2, and was told $names of 2 names"
	[ "$peers" -ge 2 ] && [ "$names" -ge 2 ] || failed=1
done
[ $failed = 0 ] && echo "PASS" || { echo "FAIL; the logs are in $T"; exit 1; }
rm -rf "$T"
