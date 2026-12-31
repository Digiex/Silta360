#!/bin/bash
# build_xenon.sh BASE [ICE]: the room code as an Xbox 360 system plugin (out/silta360.xex) and its development
# loader title (out/default.xex), built against xsdk. BASE is the address the plugin loads at; ICE is juice
# (default) or none. Needs xsdk and its toolchain plus checkouts of Mbed TLS, secp256k1 and libjuice; see
# docs/BUILDING.md. Also builds siltaload.dll, the load call for apps (ADK: the kit's folder, for its relocations
# file; DLL_BASE). Optional: LOG_ADDRESS=0x........ (a PC that receives log lines), LOG_FILE (a path on the
# console), DEV_PORT (a UDP port for commands from the network: development only).
set -e
BASE=${1:?base address, such as 0x90400000}; ICE=${2:-juice}
S=$(cd "$(dirname "$0")" && pwd); O=${BUILD:-$HOME/build/silta-xenon}
X=${XSDK:-$HOME/xsdk-adk}; T=${XSDK_GCC:-$HOME/xsdk-gcc/bin/powerpc-xsdk-elf-}
M=${MBEDTLS:?path to Mbed TLS}; K=${SECP256K1:?path to secp256k1}; J=${LIBJUICE:?path to libjuice}
# A build with any development option goes to out/dev, so that out/ only ever holds what can be given to others.
D=$S/out; [ -n "$DEV_PORT$LOG_ADDRESS$LOG_FILE$LOBBY_MEMBERS" ] && D=$S/out/dev
rm -rf $O/own $O/juice; mkdir -p $O/mbed $O/own $O/juice $D
printf '%s\n' '-DMBEDTLS_CONFIG_FILE="<mbedtls_config.h>"' "-I$S/cfg" "-I$O" -DLINK_XENON > $O/cfg.rsp
python3 $S/tools/strings.py header $O/texts_gen.h
[ -n "$LOG_ADDRESS" ] && echo "-DLOG_ADDRESS=$LOG_ADDRESS" >> $O/cfg.rsp
[ -n "$DEV_PORT" ] && echo "-DSILTA_DEV_PORT=$DEV_PORT" >> $O/cfg.rsp
# For testing overflow lobbies with few members.
[ -n "$LOBBY_MEMBERS" ] && echo "-DSILTA_LOBBY_MEMBERS=$LOBBY_MEMBERS" >> $O/cfg.rsp
# The path as it is on the console, with single backslashes: escaped here once for the response file and once for C.
[ -n "$LOG_FILE" ] && printf '%s\n' "-DLOG_FILE=\\\"$(printf '%s' "$LOG_FILE" | sed 's/\\/\\\\\\\\/g')\\\"" >> $O/cfg.rsp
CC="${T}gcc -mcpu=cell -fno-pic -std=gnu17 -Os -g -msoft-float -mno-altivec -fno-tree-loop-distribute-patterns -ffunction-sections -fdata-sections"
for f in $M/library/*.c; do
	o=$O/mbed/$(basename ${f%.c}).o
	if [ ! -e $o ] || [ $f -nt $o ] || [ $S/cfg/mbedtls_config.h -nt $o ]; then echo "$CC -w @$O/cfg.rsp -I$M/include -c $f -o $o"; fi
done | xargs -P 8 -I{} sh -c '{}'
# secp256k1: signing only, the smallest tables, its allocator and failure calls pointed at ours.
for f in secp256k1 precomputed_ecmult precomputed_ecmult_gen; do
	$CC -w -DSECP256K1_STATIC -DENABLE_MODULE_EXTRAKEYS=1 -DENABLE_MODULE_SCHNORRSIG=1 -DECMULT_WINDOW_SIZE=2 \
		-DCOMB_BLOCKS=2 -DCOMB_TEETH=5 -DUSE_EXTERNAL_DEFAULT_CALLBACKS \
		-I$K/include -I$K -c $K/src/$f.c -o $O/own/$f.o
done
JUICE=
if [ $ICE = juice ]; then
	# libjuice without its log.c (ours is in juice_shim.c), every file with the port header ahead of it.
	for f in $J/src/*.c; do
		[ $(basename $f) = log.c ] && continue
		$CC -w -DJUICE_STATIC -include $S/shim/juice_port.h -I$J/include -I$J/include/juice -I$S/shim -I$X/include \
			-c $f -o $O/juice/$(basename ${f%.c}).o
	done
	JUICE="$O/juice/*.o"
fi
OWN="util nostr ws relay room directory update texts ice_$ICE plat_xenon libc_min juice_shim main_xenon ask hook ping host_xenon link_calloc secp_calls"
for f in $OWN; do
	$CC -Wall -Wextra @$O/cfg.rsp -DSECP256K1_STATIC -I$X/include -I$M/include -I$K/include -DJUICE_STATIC \
		-include $S/shim/juice_port.h -I$J/include -I$S/shim -c $S/src/$f.c -o $O/own/$f.o
done
${T}gcc -static -nostdlib -T $X/src/xsdk_plugin.ld -Wl,--defsym=xsdk_plugin_base=$BASE -Wl,-e,silta_entry -Wl,--gc-sections \
	-Wl,-Map,$O/silta360.map -o $O/silta360.elf $O/own/*.o $JUICE $O/mbed/*.o $X/build/libxsdk_plugin.a -lgcc
cd $X
${T}objdump -d $O/silta360.elf | python3 tools/check_plugin.py
${T}size -A -x $O/silta360.elf | grep -E "^\.(text|data|bss|rodata)"
python3 tools/elf2xex.py --dll $BASE $O/silta360.elf $O/silta360.xex
TC="${T}gcc -mcpu=cell -fno-pic -std=gnu17 -O2 -g -fno-tree-loop-distribute-patterns -Wall -Wextra -Iinclude -I$S/src"
for f in loader linktest dialogtest load load_dll control_client slot move finish; do $TC -c $S/src/$f.c -o $O/$f.o; done
${T}gcc -static -nostdlib -T src/xsdk.ld -o $O/loader.elf $O/loader.o $O/load.o $O/control_client.o -Wl,--start-group -lstdc++ build/libxsdk.a -lc -lm -lgcc -Wl,--end-group
python3 tools/elf2xex.py $O/loader.elf $O/loader.xex
${T}gcc -static -nostdlib -T src/xsdk.ld -o $O/linktest.elf $O/linktest.o $O/control_client.o $O/load.o -Wl,--start-group -lstdc++ build/libxsdk.a -lc -lm -lgcc -Wl,--end-group
python3 tools/elf2xex.py $O/linktest.elf $O/linktest.xex
${T}gcc -static -nostdlib -T src/xsdk.ld -o $O/dialogtest.elf $O/dialogtest.o $O/load.o $O/control_client.o -Wl,--start-group -lstdc++ build/libxsdk.a -lc -lm -lgcc -Wl,--end-group
python3 tools/elf2xex.py $O/dialogtest.elf $O/dialogtest.xex
# update.xex: finishes an update of the app (src/finish.c).
${T}gcc -static -nostdlib -T src/xsdk.ld -o $O/update.elf $O/finish.o $O/move.o -Wl,--start-group -lstdc++ build/libxsdk.a -lc -lm -lgcc -Wl,--end-group
python3 tools/elf2xex.py $O/update.elf $O/update.xex
# siltaload.dll: the same load call for apps, movable when its relocations file is beside it.
mkdir -p $O/dll
${T}gcc -static -nostdlib -T src/xsdk_dll.ld -Wl,--defsym=xsdk_dll_base=${DLL_BASE:-0x8B000000} -Wl,-q \
	-o $O/dll/siltaload.elf $O/load_dll.o $O/load.o $O/control_client.o $O/slot.o $O/move.o build/libxsdk.a -lgcc
python3 tools/elf2xex.py --title-dll $O/dll/siltaload.elf $O/dll/siltaload.dll
rm -rf $D/lang; python3 $S/tools/strings.py files $D/lang
cp $O/silta360.xex $D/silta360.xex; cp $O/loader.xex $D/default.xex; cp $O/linktest.xex $D/linktest.xex; cp $O/dialogtest.xex $D/dialogtest.xex; cp $O/dll/siltaload.dll $D/siltaload.dll; cp $O/update.xex $D/update.xex
if [ -n "$ADK" ]; then python3 $ADK/tools/xex-relocs.py $O/dll/siltaload.elf $D/siltaload.relocs; fi
ls -la $D/*.xex $D/siltaload.*
