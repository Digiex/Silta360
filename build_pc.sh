#!/bin/bash
# build_pc.sh: the room code as a Windows program (out/silta.exe), cross-built on Linux or WSL with mingw-w64.
# Needs checkouts of Mbed TLS, secp256k1 and libjuice; see docs/BUILDING.md.
set -e
S=$(cd "$(dirname "$0")" && pwd); O=${BUILD:-$HOME/build/silta-pc}; CC=${CC:-x86_64-w64-mingw32-gcc}
M=${MBEDTLS:?path to Mbed TLS}; K=${SECP256K1:?path to secp256k1}; J=${LIBJUICE:?path to libjuice}
mkdir -p $O/mbed $O/juice $O/own $S/out
printf '%s\n' '-DMBEDTLS_CONFIG_FILE="<mbedtls_config.h>"' "-I$S/cfg" "-I$O" > $O/cfg.rsp
python3 $S/tools/strings.py header $O/strings_gen.h
CFG="@$O/cfg.rsp"
build() { # build DIR FLAGS FILE...
	local dir=$1 flags=$2; shift 2
	for f in "$@"; do
		local o=$O/$dir/$(basename ${f%.c}).o
		if [ ! -e $o ] || [ $f -nt $o ] || [ $S/cfg/mbedtls_config.h -nt $o ]; then echo "$CC -O2 -c $flags $f -o $o"; fi
	done | xargs -P 8 -I{} sh -c '{}'
}
build mbed "$CFG -I$M/include -w" $M/library/*.c
build juice "-DJUICE_STATIC -I$J/include -I$J/include/juice -w" $J/src/*.c
build own "-DSECP256K1_STATIC -DENABLE_MODULE_EXTRAKEYS=1 -DENABLE_MODULE_SCHNORRSIG=1 -I$K/include -I$K -w" \
	$K/src/secp256k1.c $K/src/precomputed_ecmult.c $K/src/precomputed_ecmult_gen.c
OWN="util nostr ws relay room directory update strings ice_juice plat_win main_pc link_calloc"
for f in $OWN; do
	$CC -O2 -g -std=gnu17 -Wall -Wextra $CFG -DJUICE_STATIC -DSECP256K1_STATIC -I$M/include -I$K/include -I$J/include \
		-c $S/src/$f.c -o $O/own/$f.o
done
$CC -static -o $S/out/silta.exe $O/own/*.o $O/mbed/*.o $O/juice/*.o -lws2_32 -lbcrypt -liphlpapi -lshell32
ls -la $S/out/silta.exe
