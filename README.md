# Avatar Studio

Change your PS4 profile picture on the console, using any image. For firmware 14.02 with GoldHEN.

**Status:** opens on a real PS4 (14.02 with GoldHEN) since version 1.05. Setting a picture there still has to be confirmed. See [What has been tested](#what-has-been-tested).

## Install

1. Copy `avatar-studio.pkg` to the top folder of a USB drive (exFAT or FAT32) and plug it into the PS4.
2. Load GoldHEN.
3. Open Settings, Debug Settings, Game, Package Installer, and choose the file.
4. Open Avatar Studio from the home screen.

## Use

Pick a picture, adjust it, check the preview, set it.

| Where pictures come from | |
|---|---|
| Inbox | Turn on the FTP server in the GoldHEN settings. From a phone or computer, connect to the address the app shows, port 2121, and copy pictures into `/data/avatars`. They appear by themselves. |
| USB | Any folder on a drive formatted as exFAT or FAT32. |
| Internal | `/data` and your screenshots. |

JPG, PNG, WebP, BMP and GIF files are converted for you. The first frame of an animation is used.

In the editor, the left stick moves the picture and the right stick zooms. The directional buttons change the rest: turn, mirror, brightness, contrast, saturation, black and white, shape and background. Square undoes, triangle starts over.

**If the old picture still shows,** sign out of the profile and back in, or restart the PS4.

**To go back,** press square on the first screen. Your original avatar is saved in `/data/avatars/backup` before the first change.

**Good to know:** this changes the picture on this console only. Other people on PSN won't see it, and signing in to PSN can bring the old one back.

## Opening it from Change avatar

The PS4's own menu can't be extended by a normal package. It takes code loaded into the menu program, written against the names 14.02 uses inside it, and those aren't published. This version can look them up:

1. Press OPTIONS, then Save menu report.
2. Copy `/data/avatars/menu-report.txt` to a computer by FTP.

The report only reads the menu files. Nothing in the menu is changed.

## Build

Needs Linux with clang 18, lld, make, curl and git. The tests also need Python 3 with Pillow and NumPy.

```bash
make deps
```

```bash
make -j4 test
```

```bash
make -j4 pkg
```

The package is written to `build/avatar-studio.pkg`. The tests save a screenshot of every screen in `build/shots`.

| Folder | |
|---|---|
| `src/core` | Decoding, editing, the avatar file format, backups, folder listing |
| `src/ui` | Renderer and screens |
| `src/ps4` | Display, controller, memory, sandbox access, menu report |

## What has been tested

On a computer: every image format, damaged files, the avatar files (read back by a second program), interrupted and failed writes, every screen, and the PS4 program's start-up, input, display and saving code against stand-ins for the system calls. The package passes the toolchain's signature and hash checks.

In the shadPS4 emulator: the finished program opening, reading a profile and pictures, using the system font files (other fonts in their place), setting an avatar and restoring the original.

On a real PS4, 14.02 with GoldHEN: version 1.05 opening, with access to the console folders.

The emulator is more forgiving than a console in some ways and different in others. It can't start the helper files in this package (`sce_module`), which are the ones Apollo Save Tool ships, and it stops on Apollo itself in the same place. It was given the toolchain's own versions of those files instead. `tools/check_programs.py` checks what the emulator can't, and the build fails if it finds a problem.

Not confirmed on a console yet: setting and restoring a picture, how soon the menu shows the new one, real speed, and the menu report.

## Thanks

Avatar file format from PS4 Profile Studio. Sandbox access from the GoldHEN Plugins SDK and libjbc (sleirsgoevy, bucanero). Packaging follows Apollo Save Tool. Built with the OpenOrbis toolchain, stb, libjpeg-turbo and libwebp. Font: Inter, under the SIL Open Font License (see `assets`).
