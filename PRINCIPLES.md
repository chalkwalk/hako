<!-- SPDX-License-Identifier: MIT -->
# Principles

> **Draft (2026-11-28).** Carried over from the ELZ_1 work this platform came from, cut to what
> applies to a platform. Not yet settled with the owner.

## North star

An ELZ_1 owner can try other instruments on their unit without risk, and a developer can go
from a checkout to their own app making sound on it in one sitting.

## The gate

A change passes if it can answer yes to each:
1. Has it run on the unit (§1)? A host test passing is not enough; *yes* is a RAM run observed
   through lab mode or by ear, recorded in the commit.
2. Can the unit still always come back (§2)? *Yes* if nothing new is flashed and every app can
   still be left; a change to the loader or the launcher's start says how it was tried.
3. Does the audio block keep its deadline (§3)? *Yes* if no new work in the main loop can take
   more than a block's slack; a slow job is split.
4. Is it readable in an evening (§4)? *No* if it adds a framework, a heap, or a file that needs
   another to make sense.

## §1 The unit is the truth

Host tests are necessary, never sufficient. Measure on the unit; the host's timing is fiction.

## §2 Never brick, always come back

Nothing above the loader is flashed; everything else is a file on the disk. Every app can be
left (three power clicks, the watchdog, the soft restart); the stock boot menu always works, and
the stock firmware can always be flashed back.

## §3 The audio block is sacred

64 frames at 48 kHz is 1.33 ms, every time. The screen, the disk and USB give way to it.

## §4 Small, readable, one file per idea

Plain C99, no frameworks, no heap on the unit. Comments say why, briefly.

## §5 Append, don't break

The app header, the SysEx protocol and the mailbox grow by adding: an older app still starts,
an older `hako` still talks to a newer launcher (`launcher N` says what it knows).

## §6 Open by construction, and clean

Our code MIT; vendored code keeps its licence and is listed. Nothing of Sonicware's.
