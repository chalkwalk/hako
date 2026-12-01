#!/bin/sh
# SPDX-License-Identifier: MIT
# The compiler for the unit: binutils 2.45, GCC 15.2 (C, C++) and newlib for tic6x-elf, built
# into third_party/tic6x (or $HAKO_GCC), with our patches to GCC (its C6x back end, its modulo scheduler). About an hour
# at -j4 (JOBS=8 if the machine is free); a few GB of disk while it builds.
#
#     toolchain/build-gcc-tic6x.sh          then `make` finds it
#
# The target libraries are built without small data (-msdata=none), so code may run with
# another program's data pointer (B14): what a loadable module needs. libstdc++ is freestanding
# (the hosted one fails to assemble).
set -eu
case "${1:-}" in -h|--help) sed -n '2,11p' "$0"; exit 0;; esac
R=$(cd "$(dirname "$0")/.." && pwd)
T=$R/third_party
P=${HAKO_GCC:-$T/tic6x}
B=binutils-2.45
G=gcc-15.2.0
N=newlib-4.5.0.20241231
mkdir -p "$T" && cd "$T"
[ -f $B.tar.xz ] || curl -sSLO https://ftp.gnu.org/gnu/binutils/$B.tar.xz
[ -f $G.tar.xz ] || curl -sSLO https://ftp.gnu.org/gnu/gcc/$G/$G.tar.xz
[ -f $N.tar.gz ] || curl -sSLO https://sourceware.org/pub/newlib/$N.tar.gz
[ -d $B ] || tar xf $B.tar.xz
[ -d $G ] || tar xf $G.tar.xz
[ -d $N ] || tar xf $N.tar.gz
export PATH="$P/bin:$PATH"

if [ ! -x "$P/bin/tic6x-elf-as" ]; then
    rm -rf build-binutils && mkdir build-binutils && cd build-binutils
    ../$B/configure --target=tic6x-elf --prefix="$P" --disable-nls --disable-werror > ../binutils-configure.log 2>&1
    make -j${JOBS:-4} MAKEINFO=true > ../binutils-build.log 2>&1
    make install MAKEINFO=true > ../binutils-install.log 2>&1
    cd "$T"
fi

ls $G/gcc/config/c6x/c6x.cc >/dev/null   # the back end is still there?
# GCC 15's C6x back end gives SPDP (type dp2, 2 cycles) no output latency against a jump
# shadow, so sched2 can issue it in a branch's last delay slot, predicated for the
# fall-through only, when the target needs it too: a float-to-double conversion then read the
# float's raw bits on the other path (a music clock ran 5000 ticks a second).
grep -q "case TYPE_DP2:" $G/gcc/config/c6x/c6x.cc || patch -d $G -p1 < "$R/toolchain/gcc-c6x-dp2-cost.patch"
# The schedulers before register allocation saw every latency as zero (no insn has a side yet,
# and the reservations all name one); -mpre-latency, on by default, gives them the real ones.
# -msms runs GCC's swing modulo scheduler on loops, splits each pipelined loop's values between
# the A and B sides, and lets SPLOOP take float loops. Measured on the unit, output bit-exact:
# fm2 -34 %, fm -21 %, surf -59 % with -msms (the patch's head has the table).
grep -q "c6x_pre_latencies_p" $G/gcc/config/c6x/c6x.cc || patch -d $G -p1 < "$R/toolchain/gcc-c6x-sched.patch"
# The swing modulo scheduler empties a loop latch of register copies (a filter's rotated state),
# so the loop pipelines (fire -17 %, organism -14 %); --param sms-mem-distance=1 (off by default)
# works out which iterations' loads and stores of one array can meet (the patch's head has both).
grep -q "sms_sink_latch_copies" $G/gcc/modulo-sched.cc || patch -d $G -p1 < "$R/toolchain/gcc-sms.patch"
(cd $G && [ -d gmp ] || ./contrib/download_prerequisites)
ln -sfn "$T/$N/newlib" $G/newlib
ln -sfn "$T/$N/libgloss" $G/libgloss
rm -rf build-gcc && mkdir build-gcc && cd build-gcc
../$G/configure --target=tic6x-elf --prefix="$P" --enable-languages=c,c++ --with-newlib \
    --disable-nls --disable-shared --disable-threads --disable-libssp --disable-libgomp \
    --disable-libquadmath --disable-libstdcxx-pch --disable-libstdcxx-verbose --disable-hosted-libstdcxx \
    --enable-lto=no --with-gnu-as --with-gnu-ld --with-pkgversion="GCC, hako: dp2 sched sms" \
    CFLAGS_FOR_TARGET="-O2 -msdata=none" CXXFLAGS_FOR_TARGET="-O2 -msdata=none" > ../gcc-configure.log 2>&1
make -j${JOBS:-4} MAKEINFO=true > ../gcc-build.log 2>&1
make install MAKEINFO=true > ../gcc-install.log 2>&1
# The Makefile builds nothing with a compiler that lacks the dp2 patch: this says which are in
printf 'gcc-c6x-dp2-cost\ngcc-c6x-sched\ngcc-sms\n' > "$P/HAKO_PATCHES"
"$P/bin/tic6x-elf-gcc" --version | head -1
