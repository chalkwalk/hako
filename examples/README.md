<!-- SPDX-License-Identifier: MIT -->
# Examples: the SDK, one step at a time

Each folder is one app, `examples/NN-name/main.c`, built by `make` into
`work/apps/name/APP.BIN`. Read them in order; each adds one thing to the last.

| | App | Adds |
|---|---|---|
| 01 | [hello](01-hello/main.c) | the main loop, text, the controls as events |
| 02 | [tone](02-tone/main.c) | sound: the audio blocks |
| 03 | [midi](03-midi/main.c) | USB MIDI in and out |
| 04 | [files](04-files/main.c) | the app's own folder, FatFs, writing the disk |
| 05 | [usbhost](05-usbhost/main.c) | the unit as a USB host: a MIDI keyboard, a stick |
| 06 | [template](06-template/main.c) | most of the SDK in one app: copy it to start your own |

## The loop

    make                                    # build them all (and the launcher)
    hako run work/apps/hello/APP.BIN        # run it from RAM: nothing is written to the unit
    hako screen text                        # what its console shows
    hako press OK                           # press a button from the computer
    hako test tests/unit/01-hello.py        # its test: run, press, check

Change `main.c`, `make`, `hako run` again: the running app is replaced in a second or two.
Three quick clicks of the power button go back to the launcher's menu.

When it's ready, install it into its own folder on the unit's disk, where the launcher lists it:

    hako install work/apps/hello/APP.BIN --as HELLO.APP     # HELLO/HELLO.APP

## Your own app

Copy `06-template/` to `examples/07-mine/` (the number orders them; the app's name is the part
after it) and `make`. Third-party code it needs goes in the Makefile: `LIBS_07-mine := fatfs`
(and `usbhost`). `sdk/README.md` says what each header does.
