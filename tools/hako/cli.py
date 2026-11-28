# SPDX-License-Identifier: MIT
"""hako: the computer's side of the Hako platform for the Sonicware ELZ_1.

Building:
    hako pack APP.out APP.BIN [--lz4]   an app's ELF as APP.BIN (format 2 with --lz4, for the disk)
    hako image loader.out ELZ_1.BIN     the loader as the update file SYSTEM UPDATE flashes
    hako check ELF...                   nothing calls outside itself

Installing (on the unit's disk, mounted from the boot menu's USB MSC; then SYSTEM UPDATE):
    hako setup [DISK]                   keep Sonicware's ELZ_1.bin in STOCK/, put Hako on
    hako uninstall [DISK]               Sonicware's ELZ_1.bin back in the root

On the unit (over USB MIDI; the launcher, or an app built with sdk/app.h):
    hako run APP.BIN                    run an app from RAM: nothing is written to the disk
    hako install FILE [--as NAME]       write NAME.APP (into NAME/) or FOLDER/FILE to the disk
    hako open NAME                      start NAME.APP from the disk
    hako stock FILE                     your Sonicware firmware onto the disk, for STOCK to start
    hako menu                           back to the launcher's menu
    hako recover                        wait for the unit after a reset, and get to the menu
    hako disk [unit|computer]           who writes the unit's disk
    hako hello                          which app runs, and its build
    hako screen text|shot|video|crc     the screen (lab mode)
    hako press NAME | key N | turn ENC N | watch | peek ADDR | hang | spin
                                        controls and memory (lab mode)
On-device tests and measurements:
    hako test SCRIPT...                 test scripts over lab (hako.testing), pass or fail
    hako film SCRIPT OUT.mp4 [--use 1,2]  a session as one MP4: the screen, the sound, the steps
    hako listen --use 1,2 | --file WAV  the line out: level, pitch, pulses, dropouts
    hako play WAV | --tone HZ           play into AUX IN
    hako clock lead|measure|start|stop  the other end of the unit's MIDI clock
The audio interface: --device or HAKO_AUDIO (and HAKO_AUDIO_CHANNELS).

`hako COMMAND --help` says more. The unit is found as the ALSA card "ELZ_1"; --dev names it.
"""
import importlib
import sys

LAB = ("hello", "screen", "press", "key", "turn", "watch", "peek", "hang", "spin", "recover")


def _lab(argv):
    from . import lab
    if argv[0] == "screen":
        if len(argv) < 2:
            raise SystemExit("hako screen text|shot|video|crc")
        argv = argv[1:]
    return lab.main(argv)


def main(argv=None):
    argv = sys.argv[1:] if argv is None else argv
    if not argv or argv[0] in ("-h", "--help", "help"):
        print(__doc__.strip())
        return 0
    cmd, rest = argv[0], argv[1:]
    if cmd in LAB:
        return _lab(argv)
    if cmd == "run":
        from . import unit
        return unit.main(rest)
    if cmd == "install":
        from . import unit
        return unit.main(["--install"] + rest)
    if cmd == "open":
        from . import lab
        return lab.main(["launch"] + rest)
    if cmd == "menu":
        from . import unit
        port = unit.launcher(None)
        port.close()
        return 0
    simple = dict(pack="appfile", image="image", check="check", disk="disk", test="test",
                  film="film", listen="listen", play="play", clock="clock", stock="stock")
    if cmd in ("setup", "uninstall"):
        from . import setup
        return setup.main(rest, cmd)
    if cmd in simple:
        try:
            mod = importlib.import_module("." + simple[cmd], __package__)
        except ModuleNotFoundError:
            raise SystemExit("hako %s: not in this checkout" % cmd)
        return mod.main(rest)
    raise SystemExit("hako: no command %r (hako --help)" % cmd)
