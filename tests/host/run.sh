#!/bin/sh
# SPDX-License-Identifier: MIT
# The host tests: the SDK's plain-C parts compiled for the computer, the flash and FAT code on a
# disk image, the SysEx protocol fed the `hako` tools' own stream, and the tools' sums. The last
# line is ALL PASS, or the number that failed. Needs gcc, python3 with numpy, and for the disk
# image sfdisk, mkfs.fat, fsck.fat and mtools.
cd "$(dirname "$0")/../.." || exit 1
here=tests/host
out=work/host
rm -rf "$out" && mkdir -p "$out"
fail=0
CC="${CC:-gcc} -std=gnu99 -O1 -Wall -Wno-unused-function -Wno-unused-variable -Wno-unknown-pragmas -Isdk"
FF="-Isdk/ext/fatfs sdk/ext/fatfs/ff.c sdk/ext/fatfs/ffunicode.c"
export MTOOLS_SKIP_CHECK=1
no() { echo "FAIL: $*"; fail=$((fail + 1)); }
has() { [ -f "$here/$1" ]; }                # (a test runs when its source is in this checkout)
build() { name=$1; shift; $CC -o "$out/$name" "$@" || { no "$name does not build"; return 1; }; }
# nothing below the disk (0x800000) may change in a flash image
below_ok() { head -c 8388608 "$1" | tr -d '\377' | wc -c | grep -qx 0; }

# plain tests: build, run
for t in paths audio_ring_test clock_test watchdog_test controls_test lab_test wav_test splash menu; do
    has $t.c && build $t $here/$t.c -lm && { "$out/$t" "$out/$t.ppm" || no $t; }
done

if has fat_test.c; then
# the disk: 8 MB of erased flash (BOOT .. the system and user regions), then an MBR with one
# FAT16 partition, as on the unit; an app's own folder with more entries than a cluster holds
dd if=/dev/zero of="$out/disk.img" bs=512 count=16384 status=none
printf 'start=63, size=16321, type=4\n' | sfdisk -q --label dos "$out/disk.img" >/dev/null
dd if=/dev/zero of="$out/part.img" bs=512 count=16321 status=none
mkfs.fat -F 16 -s 2 -S 512 -r 512 -h 63 -n HAKO "$out/part.img" >/dev/null
mmd -i "$out/part.img" ::SYNTH
for i in $(seq 10 49); do printf 'file %s\n' $i > "$out/F$i.TXT"; done
printf 'the app file\n' > "$out/SYNTH.APP"
mcopy -i "$out/part.img" "$out"/F??.TXT "$out/SYNTH.APP" ::SYNTH/
dd if="$out/part.img" of="$out/disk.img" bs=512 seek=63 conv=notrunc status=none
tr '\000' '\377' < /dev/zero | head -c 8388608 > "$out/flash.img"
cat "$out/disk.img" >> "$out/flash.img"

# the USB disk (usbmsc.h): the computer writes a new file system through SCSI WRITE (10)
if has usb_test.c && build usb_test $here/usb_test.c && build msc_test -DUSB_MSC $here/usb_test.c; then
    "$out/usb_test" || no usb_test
    cp "$out/part.img" "$out/part2.img"
    python3 -I -c "import random,sys;random.seed(1);open(sys.argv[1],'wb').write(random.randbytes(1500000))" "$out/big.bin"
    mcopy -i "$out/part2.img" "$out/big.bin" ::BIG.BIN && mmd -i "$out/part2.img" ::DIR
    cp "$out/disk.img" "$out/new.img"
    dd if="$out/part2.img" of="$out/new.img" bs=512 seek=63 conv=notrunc status=none
    if "$out/msc_test" "$out/flash.img" "$out/new.img" "$out/msc.img"; then
        dd if="$out/msc.img" of="$out/back.img" bs=512 skip=$((16384 + 63)) count=16321 status=none
        fsck.fat -n "$out/back.img" >/dev/null && mcopy -n -i "$out/back.img" ::BIG.BIN "$out/big2.bin" &&
            cmp -s "$out/big.bin" "$out/big2.bin" && below_ok "$out/msc.img" &&
            echo "PASS: USB disk: the computer's writes, fsck clean, BIG.BIN read back equal" ||
            no "USB disk: fsck, BIG.BIN or the flash below the disk"
    else
        no msc_test
    fi
fi

# fat.h and fatw.h: read, write TEST.TXT and RUNS.TXT twice; fsck and mtools agree
if build fat_test $here/fat_test.c; then
    "$out/fat_test" "$out/flash.img" && "$out/fat_test" "$out/flash.img" || no fat_test
    dd if="$out/flash.img" of="$out/part.img" bs=512 skip=$((16384 + 63)) count=16321 status=none
    mcopy -n -i "$out/part.img" ::TEST.TXT ::RUNS.TXT "$out/"
    want=$(python3 -I -c "import hashlib;print(hashlib.sha256(b''.join(b'line %04d: the quick brown fox jumps over the lazy dog\n'%i for i in range(200))).hexdigest())")
    fsck.fat -n "$out/part.img" >/dev/null && [ "$(sha256sum "$out/TEST.TXT" | cut -d' ' -f1)" = "$want" ] &&
        [ "$(cat "$out/RUNS.TXT")" = 2 ] && below_ok "$out/flash.img" &&
        echo "PASS: fatw: TEST.TXT and RUNS.TXT as written, fsck clean" || no "fatw: TEST.TXT, RUNS.TXT or fsck"
fi

# FatFs on the internal disk (ffdisk.h "1:"): a folder, a long name, read back by mtools
if has ffdisk_test.c && build ffdisk_test $here/ffdisk_test.c $FF; then
    "$out/ffdisk_test" "$out/flash.img" || no ffdisk_test
    dd if="$out/flash.img" of="$out/part.img" bs=512 skip=$((16384 + 63)) count=16321 status=none
    fsck.fat -n "$out/part.img" >/dev/null && mcopy -n -i "$out/part.img" "::APPS/A long file name.bin" "$out/long.bin" &&
        python3 -I -c "import sys;d=open(sys.argv[1],'rb').read();assert d==bytes((i*7+i//251)&255 for i in range(50000))" "$out/long.bin" &&
        mtype -i "$out/part.img" ::HELLO.TXT | grep -qx 'hello from FatFs' && below_ok "$out/flash.img" &&
        echo "PASS: FatFs files seen by mtools, fsck clean" || no "FatFs: fsck, the long name or HELLO.TXT"
fi
# an install's side on the disk (asxdisk.h): folders made, a write the disk can't hold removed, FREE's sums
if has asxdisk_test.c && build asxdisk_test $here/asxdisk_test.c $FF; then
    "$out/asxdisk_test" "$out/flash.img" || no asxdisk_test
fi

# the background writer (flashbg.h) under FatFs, on a busy chip; the disk still clean after
if has flashbg_test.c && build flashbg_test $here/flashbg_test.c $FF; then
    "$out/flashbg_test" "$out/flash.img" | tail -n 1 || no flashbg_test
    dd if="$out/flash.img" of="$out/part.img" bs=512 skip=$((16384 + 63)) count=16321 status=none
    fsck.fat -n "$out/part.img" >/dev/null || no "fsck after flashbg"
fi
fi

# apps over SysEx (appsysex.h): `hako run --dump` and `hako install --dump` into the parser
if has asx_test.c && build asx_test $here/asx_test.c; then
    python3 -I - "$out/app.bin" <<'PY'
import os, struct, sys, zlib
block = bytes((i * 13) & 255 for i in range(20000))
hdr = struct.pack("<4s5I8x", b"eapp", 1, 0xC1800000, len(block), 0xC1800000, zlib.crc32(block))
open(sys.argv[1], "wb").write(hdr + block)
PY
    python3 -I tools/bin/hako run --dump "$out/app.syx" "$out/app.bin" >/dev/null 2>&1 &&
        "$out/asx_test" "$out/app.bin" "$out/app.syx" || no "asx_test: run"
    printf 'some sounds\n' > "$out/PIANO.SND"
    python3 -I tools/bin/hako install --dump "$out/file.syx" "$out/PIANO.SND" --as SYNTH/SOUNDS/PIANO.SND >/dev/null 2>&1 &&
        "$out/asx_test" "$out/PIANO.SND" "$out/file.syx" SYNTH/SOUNDS/PIANO.SND || no "asx_test: install"
    # a path longer than the old FILE's 32 bytes: FILE_LONG (launcher 8)
    long=SYNTH/SOUNDS/STRINGS/ENSEMBLE/WARM/SLOW/PIANO_STRINGS1.SND
    python3 -I tools/bin/hako install --dump "$out/long.syx" "$out/PIANO.SND" --as $long >/dev/null 2>&1 &&
        "$out/asx_test" "$out/PIANO.SND" "$out/long.syx" $long || no "asx_test: install, a long path"
fi

# the soft restart's vector table (rescue.h), disassembled by binutils for tic6x
od="${HAKO_GCC:-third_party/tic6x}/bin/tic6x-elf-objdump"
if ! has rescue_test.c; then
    :
elif [ -x "$od" ] && build rescue_test $here/rescue_test.c; then
    "$out/rescue_test" "$out/vec.bin" 0xC1821140
    d=$("$od" -D -b binary -m tic6x -EL "$out/vec.bin")
    echo "$d" | grep -q "80:.*stw .D2T2 b10,\*b15--(8)" && echo "$d" | grep -q "84:.*mvk .S2 4416,b10" &&
    echo "$d" | grep -q "88:.*mvkh .S2 3246522368,b10" && echo "$d" | grep -q "8c:.*b .S2 b10" &&
    echo "$d" | grep -q "90:.*ldw .D2T2 \*++b15(8),b10" && echo "$d" | grep -q "20:.*b .S2 nrp" &&
    echo "$d" | grep -q "60:.*b .S2 irp" &&
        echo "PASS: rescue: INT4's vector saves B10, branches to 0xC1821140, restores it; NMI and the rest return" ||
        no "rescue: the vector table disassembles wrong"
else
    echo "SKIP: rescue (no tic6x objdump: toolchain/build-gcc-tic6x.sh)"
fi

# the tools: their file formats and sums, and the install paths agreeing with the launcher's
for t in $here/*.py; do
    [ -f "$t" ] || continue
    python3 -I "$t" || no "$t"
done

[ $fail = 0 ] && echo "ALL PASS" || echo "$fail FAILED"
[ $fail = 0 ]
