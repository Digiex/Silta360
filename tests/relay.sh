#!/bin/bash
# A relay that closes a subscription (tests/fake/relay.py, on this PC) is asked again, and one that refuses for good
# is not. Two members of out/silta.exe (see build_pc.sh) have only that relay; the first one's subscription is
# closed before the second joins, so they can only connect when the first subscribed again. Needs Python and openssl:
#   bash tests/relay.sh
S=$(cd "$(dirname "$0")/.." && pwd)
T=$(mktemp -d); W=$(cygpath -m "$T" 2> /dev/null || echo "$T")
PORT=$((20000 + RANDOM % 20000))
MSYS2_ARG_CONV_EXCL='/CN' openssl req -x509 -newkey rsa:2048 -nodes -days 2 -subj /CN=localhost \
	-addext "subjectAltName=DNS:localhost" -keyout "$T/key.pem" -out "$T/cert.pem" 2> /dev/null
relay() { # relay LOG REASON TIMES : starts it
	python "$S/tests/fake/relay.py" "$PORT" "$W/cert.pem" "$W/key.pem" "$W/$1" "$2" "$3" & RELAY=$!
	sleep 1.5
}
member() { # member LOG SECONDS
	SILTA_NO_STUN=1 SILTA_RELAY="wss://localhost:$PORT" SILTA_ROOTS="$W/cert.pem" SILTA_LOG="$W/$1" \
		"$S/out/silta.exe" "silta-relay-test" - "$2" > /dev/null 2>&1
}
failed=0
relay closed.txt "error: closed for a test" 1
member 1.log 24 & FIRST=$!
sleep 7
member 2.log 15 & wait $FIRST $!
kill $RELAY; wait $RELAY 2> /dev/null
if grep -q "^closed room" "$T/closed.txt" && grep -q "connected to peer" "$T/1.log" && grep -q "connected to peer" "$T/2.log"
then echo "a closed subscription: made again, the members connected"
else echo "FAIL: a closed subscription"; failed=1; fi
PORT=$((PORT + 1))
relay refused.txt "blocked: not for this test" 100
member 3.log 20
kill $RELAY; wait $RELAY 2> /dev/null
ASKED=$(grep -c "^subscribed room" "$T/refused.txt")
if [ "$ASKED" = 1 ]; then echo "a refused subscription: asked once"
else echo "FAIL: a refused subscription was asked for $ASKED times"; failed=1; fi
[ $failed = 0 ] && echo PASS || { echo "the logs are in $T"; exit 1; }
rm -rf "$T"
