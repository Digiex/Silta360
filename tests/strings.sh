#!/bin/bash
# strings.sh: the plugin's texts and languages, with out/silta.exe (build_pc.sh). No network.
set -e
S=$(cd "$(dirname "$0")/.." && pwd); T=$S/out/strings-test; rm -rf $T; mkdir -p $T; X=$S/out/silta.exe
P=$(command -v python3 || command -v python)
fail() { echo "FAIL: $1"; exit 1; }
$P $S/tools/strings.py check || fail "the checks of the translations"
$P $S/tools/strings.py files $T
# English without a file; every text has something.
$X --strings - > $T/en.txt
grep -q '^taken 0 of' $T/en.txt || fail "English takes no file"
! grep -q '^[0-9]*|0|' $T/en.txt || fail "an empty English text"
# A translation: all taken, placeholders filled, nothing longer than fits a notification with its longest argument.
for f in $T/silta360.*.txt; do
	$X --strings $f > $T/out.txt
	head -1 $T/out.txt | grep -q "^taken \([0-9]*\) of \1$" || fail "$(basename $f): $(head -1 $T/out.txt)"
	! grep -q '{[0-9]}' $T/out.txt || fail "$(basename $f): a placeholder left"
done
# A file with a wrong placeholder, an unknown name, a comment, a byte order mark and no last line end.
printf '\xef\xbb\xbfNotify.Update=P\xc3\xa4ivitys\r\n# note\nNotify.LobbyClosed=no code here\nNo.Such=x\nButton.OK=Selv\xc3\xa4' > $T/odd.txt
$X --strings $T/odd.txt > $T/odd.out
grep -q '^taken 2 of' $T/odd.out || fail "odd file: $(head -1 $T/odd.out)"
grep -q '|P.*ivitys|' $T/odd.out || fail "the first line after a byte order mark"
grep -q '|lobby A is closed|' $T/odd.out || fail "a text with other placeholders falls back to English"
grep -q '|5|6|Selv' $T/odd.out || fail "the last line without a line end, counted in characters"
# A cut never ends inside a character: 23 bytes of a text with two-byte letters.
printf 'Notify.Update=\xc3\xa4\xc3\xa4\xc3\xa4\xc3\xa4\xc3\xa4\xc3\xa4\xc3\xa4\xc3\xa4\xc3\xa4\xc3\xa4\xc3\xa4\xc3\xa4\xc3\xa4\xc3\xa4\n' > $T/cut.txt
$X --strings $T/cut.txt | grep '|14|22|' > /dev/null || fail "a cut inside a character"
# The languages looked for.
want() { [ "$($X --strings - "$1" $2 $3 | tail -1)" = "candidates $4" ] || fail "languages for '$1' $2 $3: $($X --strings - "$1" $2 $3 | tail -1)"; }
want "" 1 11 "fi en-fi en"
want "" 9 4 "pt-br pt"
want "" 5 31 "es-es es"
want "" 8 34 "zh-hant"
want "" 13 32 "sv sv-se"
want "" 1 36 "en-us en"
want "pt-pt" 1 36 "pt-pt pt"
want "zh-hans" 1 36 "zh-hans"
want "fi" 2 20 "fi"
rm -rf $T
echo PASS
