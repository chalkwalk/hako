---
sidebar_position: 6
slug: /copying-apps
title: Copy apps by hand
---

<!-- SPDX-License-Identifier: MIT -->

Without Chrome or Edge, you can copy an app onto the unit as files. Every app lives in a folder
of its own, named like the app: `SHUTTLE/` holds `SHUTTLE.APP` and everything it uses.

1. Download the app's release zip and unzip it. Inside is the app's folder, ready to copy.
2. On the unit, go to the launcher's menu (three quick clicks of the power button from an app).
   While the menu shows, the unit is a USB disk for the computer.
3. Copy the app's folder to the root of the unit's disk. If an older copy is there, replace its
   files. Leave the app's `DATA/` folder alone if you want to keep what you saved in it.
4. Eject the disk on the computer. The app appears in the menu.

Names are 8.3, in capitals: `SYNTH.APP`, not `My Synth.app`.

**From a USB stick:** with no computer on the unit's USB port, plug in a FAT stick through a USB
OTG adapter. The apps on the stick are listed after the unit's own, marked `usb`. An app can run
from the stick, but an app that loads its own files may want them on the unit's disk; its notes
say so.

**For developers:** `hako install` copies an app from a checkout over USB MIDI
([The hako command](../developers/tools.md)).
