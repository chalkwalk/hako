/* SPDX-License-Identifier: MIT */
/* Host test of sdk/rescue.h's vector table: built for an interrupt routine's address, it is
 * written out for tools/../tic6x-elf-objdump (run.sh checks the disassembly): INT4 saves B10,
 * loads the address with MVKL/MVKH, branches, restores B10 in the delay slots; NMI returns
 * through NRP, the others through IRP; each entry is 8 32-bit words.
 *   rescue_test OUT.bin ADDR */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#define RESCUE_HOST
#include "rescue.h"

int main(int argc, char **argv)
{
    static uint32_t t[128];
    FILE *f;
    if (argc < 3)
        return 2;
    rescue_vectors_build(t, (uint32_t)strtoul(argv[2], 0, 0));
    f = fopen(argv[1], "wb");
    fwrite(t, 4, 128, f);
    fclose(f);
    return 0;
}
