#!/bin/bash
# The spares of a relay list, with five relays on this PC (tests/fake/relay.py): of the first three, the second is down
# and the third refuses, so the two spares take their places. Once the second works, the last spare is left for it.
# Beside it, two members whose first three relays are all down meet at a spare. Needs Python and openssl:
#   bash tests/fallback.sh
S=$(cd "$(dirname "$0")/.." && pwd)
T=$(mktemp -d); W=$(cygpath -m "$T" 2> /dev/null || echo "$T")
P=$((20000 + RANDOM % 20000)); STARTED=
MSYS2_ARG_CONV_EXCL='/CN' openssl req -x509 -newkey rsa:2048 -nodes -days 2 -subj /CN=localhost \
	-addext "subjectAltName=DNS:localhost" -keyout "$T/key.pem" -out "$T/cert.pem" 2> /dev/null
relay() { # relay NUMBER [REASON TIMES] : starts it
	python "$S/tests/fake/relay.py" $((P + $1)) "$W/cert.pem" "$W/key.pem" "$W/relay$1.txt" "$2" ${3:-0} &
	STARTED="$STARTED $!"
}
list() { for n in "$@"; do printf 'wss://localhost:%s ' $((P + n)); done; }
member() { # member LOG SECONDS LIST
	SILTA_NO_STUN=1 SILTA_RELAY="$3" SILTA_RELAY_FAST=1 SILTA_ROOTS="$W/cert.pem" SILTA_LOG="$W/$1" \
		"$S/out/silta.exe" "silta-fallback-$1" - "$2" > /dev/null 2>&1
}
together() {
	SILTA_NO_STUN=1 SILTA_RELAY="$3" SILTA_RELAY_FAST=1 SILTA_ROOTS="$W/cert.pem" SILTA_LOG="$W/$1" \
		"$S/out/silta.exe" "silta-fallback-together" - "$2" > /dev/null 2>&1
}
relay 1; relay 3 "blocked: not for this test" 100; relay 4; relay 5
sleep 1.5
member one.log 55 "$(list 1 2 3 4 5)" & M="$!"
together two.log 40 "$(list 6 7 8 4 5)" & M="$M $!"
together three.log 40 "$(list 6 7 8 4 5)" & M="$M $!"
sleep 30; relay 2
wait $M
kill $STARTED; wait $STARTED 2> /dev/null
failed=0
check() { if [ "$2" = 1 ]; then echo "ok    $1"; else echo "FAIL  $1"; failed=1; fi; }
has() { grep -q "$2" "$T/$1" && echo 1 || echo 0; }
# The relays connected at the end, by number.
END=$(sed -n "s/.*relay wss:\/\/localhost:\([0-9]*\): \(connected\|connection lost\|left for\).*/\1 \2/p" "$T/one.log" |
	awk -v p=$P '{ on[$1 - p] = $2 == "connected" } END { for (i = 1; i <= 5; i++) if (on[i]) printf "%d ", i }')
MOST=$(sed -n "s/.*relays up \([0-9]*\),.*/\1/p" "$T/one.log" | sort -n | tail -1)
check "the last spare was used while the second was down" "$(has one.log "localhost:$((P + 5)): connected")"
check "it was left for the second once that worked" "$(has one.log "localhost:$((P + 5)): left for")"
check "never more than three at once (most: $MOST)" "$([ "$MOST" = 3 ] && echo 1)"
echo "      connected last: $END"
check "two members without the first three met at a spare" \
	"$([ "$(has two.log 'connected to peer')$(has three.log 'connected to peer')" = 11 ] && echo 1)"
[ $failed = 0 ] && echo PASS || { echo "the logs are in $T"; exit 1; }
rm -rf "$T"
