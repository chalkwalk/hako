---
slug: /faq
sidebar_position: 8
title: FAQ
---

<!-- SPDX-License-Identifier: MIT -->

## Can it brick my unit?

Hako changes one thing in the flash, the system program, with the unit's own SYSTEM UPDATE. The
bootloader and its boot menu are never written, so SYSTEM UPDATE with Sonicware's file always
brings the stock firmware back ([Going back](./going-back.md)). The SDK's flash writer refuses any
address outside the USB disk's area.

## Can I still use the stock synth?

Yes. Put your own copy of Sonicware's firmware in `STOCK/` on the unit's disk and choose STOCK in
the launcher's menu: it starts the stock instrument from that file, without flashing, and it
becomes the default, so the unit starts as the stock synth at power-on. Hold MENU while switching
on for Hako's menu ([Keep the stock synth](./keep-stock.md)). It is tested with Sonicware's v7.0.

## Is this Sonicware's?

No. Hako is not by, affiliated with or supported by Sonicware, and contains nothing of
Sonicware's firmware. Questions about Hako go to its GitHub issues, not to Sonicware.

## Does it work on the ELZ_1 *play*, *core*, or the SmplTrek?

Not as it is, and it has never been tried. They are built around the same DSP, so a port may be
possible, but their screens, controls and memory differ.

## Will my presets survive?

Hako's apps don't read or write the presets. The stock firmware's presets are kept in their own
area of the flash, which Hako never writes. (Whether SYSTEM UPDATE itself keeps them is
Sonicware's to say: back them up first.)

## Why GCC and a patch?

So that everything can be built from source by anyone. GCC 15's C6000 back end has a cost bug
that makes some loops wrong without a warning; the patch in `toolchain/` fixes it, and the build
refuses a compiler without it.

## Windows or macOS?

The browser sender (`tools/web/sendapp.html`, in Chrome or Edge) runs and installs apps from any
computer. Building needs Linux (or a Linux VM or WSL).

## Where are the instruments?

Hako is the platform. Instruments are apps built on it, in their own repositories.
