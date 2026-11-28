---
sidebar_position: 5
slug: /apps
title: Get apps
---

<!-- SPDX-License-Identifier: MIT -->

The **[Apps page](pathname:///apps/)** lists apps for Hako. You can try each one on the unit from
the browser, then install it if you like it.

You need:
- Chrome or Edge on a computer (the page needs Web MIDI with SysEx, which other browsers may not
  offer);
- the unit on USB, showing **the launcher's menu**. An app built with Hako's SDK is asked to go
  back to the menu by itself.

When the browser asks whether the page may use MIDI devices, allow it. Then pick the unit's MIDI
port, which has `ELZ` in its name.

- **Try it** sends the app into the unit's memory and starts it. Nothing is written to the disk.
  Three quick clicks of the power button bring the menu back, and the app is gone. Some apps need
  their files on the disk to run, such as instruments with sounds. Try it installs those files
  first, and the page says so.
- **Install** writes the app's folder to the unit's disk, with the app and all its files, so it
  is in the menu from then on. The page checks each file against the catalogue before writing
  anything. With launcher 8 or later it also checks that the disk has room.

The page writes only inside the app's own folder, such as `SHUTTLE/`. Apps, songs and settings
in other folders stay as they are.

If something goes wrong, the page says what. These are the most common problems:
- **"needs Chrome or Edge, over https, with the unit's launcher menu showing"**: one of those
  three is missing. If the unit is running an app that wasn't built with Hako's SDK, three
  clicks of the power button bring the menu back.
- **"eject the USB disk first"**: the unit's disk is open on the computer. Eject it there, then
  try again.
- **"not enough room on the unit's disk"**: delete an app you no longer use. On the unit, pick it
  in the menu and press MINUS then OK, which empties its `DATA/` folder. To remove the whole
  app, delete its folder from the computer.

## Adding an app to the page

The page lists the catalogues in `website/static/apps/catalogues.json` in Hako's repository. A
catalogue is a JSON file that names the app's folder and its files, each with a URL, a size and a
SHA-256. The format is at the top of `website/static/apps/catalogue.mjs`. Host it on a site
that sends the CORS header, as GitHub Pages does, then open a pull request. To test one before
it's listed, open `/apps/?catalogue=URL`.
