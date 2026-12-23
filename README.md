# Avatar Studio

Change your PS4 profile picture on the console, using any image: your own, or one you find online from inside the app. For firmware 14.02 with GoldHEN.

**Status:** version 1.07 runs on a real PS4 (14.02 with GoldHEN). Version 1.08 has been tested on a computer and in an emulator, not on a console yet. See [What has been tested](#what-has-been-tested).

## Install

1. Copy `avatar-studio.pkg` to the top folder of a USB drive (exFAT or FAT32) and plug it into the PS4.
2. Load GoldHEN.
3. Open Settings, Debug Settings, Game, Package Installer, and choose the file.
4. Open Avatar Studio from the home screen.

## Use

Pick a picture, adjust it, check the preview, set it.

| Where pictures come from | |
|---|---|
| Inbox | The folder `/data/avatars`. Pictures without their background are saved here. Square deletes a picture. To send pictures from a phone or computer, turn on the FTP server in the GoldHEN settings and connect to the PS4's address, port 2121. They appear by themselves. |
| USB | Any folder on a drive formatted as exFAT or FAT32. |
| Internal | `/data` and your screenshots. |
| Wallhaven | Press X and type what you're looking for. See [Wallhaven](#wallhaven). |

JPG, PNG, WebP, BMP and GIF files are converted for you. The first frame of an animation is used.

In the editor, the left stick moves the picture and the right stick zooms. The directional buttons change the rest: turn, mirror, brightness, contrast, saturation, black and white, shape and background. Square undoes, triangle starts over.

**Remove background** cuts out the subject on the PS4 itself; nothing is uploaded. It also saves a see-through copy in the Inbox as `<name>-cutout.png`. It works best with one clear subject, and says so when it can't find one.

**Background** offers plain colours, 12 landscapes and 12 patterns. They show wherever the picture is see-through or doesn't reach.

**Advanced options** adds three more rows:

| | |
|---|---|
| Draw | Pen, brush, marker, neon, spray and eraser, in 20 colours. Move the cursor with the left stick and hold X or R2 to draw, or slide a finger over the touchpad and press it to draw. L1 and R1 change the size. |
| Add a sticker | Puts any other picture on top, from the same four places. Move, size, turn and mirror it, make it fainter, or remove its background. |
| Layers | Every sticker, drawing and the main picture, front first. L1 and R1 move the chosen one forward or back. Up to 24. |

**If the old picture still shows,** sign out of the profile and back in, or restart the PS4.

**To go back,** press OPTIONS on the first screen, then Restore original avatar. Your original avatar is saved in `/data/avatars/backup` before the first change.

**Good to know:** this changes the picture on this console only. Other people on PSN won't see it, and signing in to PSN can bring the old one back.

## Wallhaven

Pictures come from [wallhaven.cc](https://wallhaven.cc), only those marked safe for work. Nothing to sign up for and no key needed. Square starts another search. Many of these pictures belong to someone: fine for your own profile, but check before you publish them elsewhere.

Wallhaven allows 45 requests a minute from one address. If it changes its pages or closes, the search stops working until the app is updated.

The search works over secure connections only. The date and time of the PS4 have to be right for that.

## Opening it from Change avatar

The PS4's own menu can't be extended by a normal package. It takes code loaded into the menu program, written against the names 14.02 uses inside it, and those aren't published. This version can look them up:

1. Press OPTIONS, then Save menu report.
2. Copy `/data/avatars/menu-report.txt` to a computer by FTP.

The report only reads the menu files. Nothing in the menu is changed.

## Build

Needs Linux with clang 18, lld, make, curl and git, and a processor with AVX for the tests. The tests also need openssl and Python 3 with Pillow and NumPy.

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
| `src/core` | Decoding, editing, layers, pens, the background remover, reading search answers, the avatar file format, backups, folder listing |
| `src/net` | Secure web requests |
| `src/ui` | Renderer, motion and screens |
| `src/ps4` | Display, controller, memory, network, sandbox access, menu report |
| `assets` | Fonts, the generated backgrounds, the remover's network, trusted certificates |

The backgrounds, the network and the certificates are packed by `tools/make_scenes.py`, `tools/make_cutout.py` and `tools/make_roots.py`.

## What has been tested

On a computer: every image format, damaged files, the avatar files (read back by a second program), interrupted and failed writes, every screen and every change between screens and menus, layers, pens, the background remover (compared with the official program for the same network), secure connections (wrong names, wrong dates, unknown certificates, garbled answers, lost and stalled connections), and the PS4 program's start-up, input, network, display and saving code against stand-ins for the system calls. The tests were also run with memory checks, and the ones that use several threads with a check for races. The package passes the toolchain's signature and hash checks.

In the shadPS4 emulator, version 1.08: opening, a folder of 244 large screenshots (scrolled to the end, left and opened again), deleting a picture, searching Wallhaven for real, editing, setting an avatar and restoring the original. Removing a background, choosing another, drawing and stickers were tried there in version 1.07, the system font files (other fonts in their place) in an earlier one.

On a real PS4, 14.02 with GoldHEN: version 1.07 opens, shows the console's folders and saves to the Inbox. It switched the console off once, on entering a folder of screenshots. The cause isn't proven. What 1.08 does differently is in [the design note](docs/superpowers/specs/2026-12-23-simpler-screens-design.md).

The emulator is more forgiving than a console in some ways and different in others. It can't start the helper files in this package (`sce_module`), which are the ones Apollo Save Tool ships, and it stops on Apollo itself in the same place. It was given the toolchain's own versions of those files instead. `tools/check_programs.py` checks what the emulator can't, and the build fails if it finds a problem, or if the program needs a system function that isn't in `tools/ps4_functions.txt`.

Not confirmed on a console yet: version 1.08 as a whole, setting and restoring a picture, how soon the menu shows the new one, and the menu report.

## Thanks

Avatar file format from PS4 Profile Studio. Sandbox access from the GoldHEN Plugins SDK and libjbc (sleirsgoevy, bucanero). Packaging follows Apollo Save Tool. Built with the OpenOrbis toolchain, stb, libjpeg-turbo and libwebp.

- Font: Inter, under the SIL Open Font License (`assets/OFL-Inter.txt`).
- Background remover: the small [U-2-Net](https://github.com/xuebinqin/U-2-Net) by Xuebin Qin and others, Apache License 2.0 (`assets/Apache-2.0.txt`), from the file published with [rembg](https://github.com/danielgatis/rembg). Its numbers are repacked into `assets/cutout.bin`, otherwise unchanged.
- Secure connections: [Mbed TLS](https://github.com/Mbed-TLS/mbedtls), used under the Apache License 2.0.
- Trusted certificates: Mozilla's list, from [certifi](https://github.com/certifi/python-certifi), Mozilla Public License 2.0. `assets/roots.bin` is that list in a smaller form.
- Search: Wallhaven. This app isn't connected with it, or with Sony.
