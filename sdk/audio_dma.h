/* SPDX-License-Identifier: MIT */
/* The audio DMA stopped and forgotten, for audio_hw.h and for the launcher, which has no audio
 * of its own but must not let an app's go on writing (see below). Needs cc.h's REG32. */
#ifndef AUDIO_DMA_H
#define AUDIO_DMA_H

#ifndef EDMA_CC0
#define EDMA_CC0        0x01C00000
#endif
#define AUDIO_DMA_ECR   (EDMA_CC0 + 0x1008)
#define AUDIO_DMA_EECR  (EDMA_CC0 + 0x1028)
#define AUDIO_DMA_SECR  (EDMA_CC0 + 0x1040)
#define AUDIO_DMA_PARAM(n) (EDMA_CC0 + 0x4000 + 32 * (n))
#define AUDIO_DMA_PSC0  0x01C10000
#define AUDIO_DMA_CHS   (1u << 1 | 1u << 0)  /* McASP0 TX (1) and RX (0), as audio_hw.h */

/* The audio DMA stopped and forgotten: its events off and pending ones dropped, and its PaRAM
 * sets (the channels' and the linked blocks') made null, so nothing can start it into an app's
 * old buffers. Stopping the events was not enough: after an app had gone back to the launcher,
 * its input DMA ran on into the old rx_buf, in the middle of the next app as it loaded
 * (2026-11-18: "CRC mismatch" from the stick and the internal disk alike, till a power cycle;
 * the launcher's compare found 3 blocks changing at an app's rx_buf). Something starts the events
 * again (the bootloader's set-up, likely: these are the channels it leaves running). audio_start_dma() sets
 * the PaRAM up anew, so an app resumed after the menu is unaffected. */
static void audio_dma_forget(void)
{
    static const unsigned char sets[] = { 0, 1, 64, 65, 66, 67, 68 }   /* (68: a three-block app's) */;
    unsigned i, j;
    if ((REG32(AUDIO_DMA_PSC0 + 0x800) & 0x3F) != 3)  /* EDMA3 CC0 off: nothing has run */
        return;
    REG32(AUDIO_DMA_EECR) = AUDIO_DMA_CHS;
    REG32(AUDIO_DMA_ECR) = AUDIO_DMA_CHS;
    REG32(AUDIO_DMA_SECR) = AUDIO_DMA_CHS;
    for (i = 0; i < sizeof sets; i++) {
        volatile uint32_t *p = (volatile uint32_t *)AUDIO_DMA_PARAM(sets[i]);
        for (j = 0; j < 8; j++)
            p[j] = 0;
        p[5] = 0xFFFF;                      /* a null set: no counts, no link */
    }
}

#endif
