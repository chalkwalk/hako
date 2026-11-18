/* SPDX-License-Identifier: MIT */
/* TinyUSB configuration for the ELZ_1 (C6748 USB0 as a host): a hub, USB sticks (MSC) and
 * a class-compliant MIDI interface, polled from the main loop (no OS, no interrupts). */

#ifndef TUSB_CONFIG_H_
#define TUSB_CONFIG_H_

#define CFG_TUSB_MCU                OPT_MCU_TM4C123 /* the same MUSB core; see TM4C123.h */
#define CFG_TUSB_OS                 OPT_OS_NONE
#define CFG_TUSB_DEBUG              0
#define CFG_TUH_MEM_SECTION
#define CFG_TUH_MEM_ALIGN           __attribute__((aligned(4)))

#define CFG_TUH_ENABLED             1
#define CFG_TUH_MAX_SPEED           OPT_MODE_FULL_SPEED
#define BOARD_TUH_RHPORT            0

#define CFG_TUH_ENUMERATION_BUFSIZE 512
#define CFG_TUH_HUB                 1
#define CFG_TUH_DEVICE_MAX          (4 * CFG_TUH_HUB + 1)
#define CFG_TUH_MSC                 1
#define CFG_TUH_MSC_MAXLUN          1
#define CFG_TUH_MIDI                1
#define CFG_TUH_CDC                 0
#ifndef CFG_TUH_HID                         /* (toys/delve's library sets it: keyboards and mice) */
#define CFG_TUH_HID                 0
#endif
#define CFG_TUH_VENDOR              0

#endif
