# Avatar Studio

Change your PS4 profile picture on the console, using any image: your own, or one you find online from inside the app. For firmware 14.02 with GoldHEN.

**Status:** version 1.05 opens on a real PS4 (14.02 with GoldHEN). Version 1.07 has been tested on a computer and in an emulator, not on a console yet. See [What has been tested](#what-has-been-tested).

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
| Online | Type what you're looking for. See [Online search](#online-search). |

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

**To go back,** press square on the first screen. Your original avatar is saved in `/data/avatars/backup` before the first change.

**Good to know:** this changes the picture on this console only. Other people on PSN won't see it, and signing in to PSN can bring the old one back.

## Online search

Press R1 until Online, then X, and type. Nothing to sign up for and no key needed. In the search box, L1 and R1 switch between two kinds:

- **Pictures** come from [Wallhaven](https://wallhaven.cc). If it finds nothing or can't be reached, the app asks [Wikimedia Commons](https://commons.wikimedia.org), then [Openverse](https://openverse.org). Google isn't among them because its [search service for apps](https://developers.google.com/custom-search/v1/overview) takes no new customers and ends on January 1, 2027. Many of these pictures belong to someone: fine for your own profile, but check before you publish them elsewhere.
- **PSN avatars** are the ones that are free on PlayStation Store, listed by [psnavatar.com](https://psnavatar.com). Type a game, or nothing to see them all. The pictures come from PlayStation's servers, so they don't load if your PS4 blocks those by DNS. Avatars that cost money are left out, because the picture is what's being sold.

These services limit how much one address can ask for: Wallhaven 45 requests a minute, Openverse 10 searches a day. If one changes its pages or closes, that part stops working until the app is updated.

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

In the shadPS4 emulator, version 1.07: opening, searching Wallhaven and psnavatar.com for real, opening and editing the results, removing a background, choosing another, drawing, adding a sticker, setting the avatar, and restoring the original byte for byte. Using the system font files (other fonts in their place) was checked there with an earlier version.

On a real PS4, 14.02 with GoldHEN: version 1.05 opening, with access to the console folders.

The emulator is more forgiving than a console in some ways and different in others. It can't start the helper files in this package (`sce_module`), which are the ones Apollo Save Tool ships, and it stops on Apollo itself in the same place. It was given the toolchain's own versions of those files instead. `tools/check_programs.py` checks what the emulator can't, and the build fails if it finds a problem, or if the program needs a system function that isn't in `tools/ps4_functions.txt`.

Not confirmed on a console yet: setting and restoring a picture, how soon the menu shows the new one, real speed, everything new in 1.07 (the online search above all), and the menu report. Wikimedia Commons and Openverse are tested with saved answers only.

## Thanks

Avatar file format from PS4 Profile Studio. Sandbox access from the GoldHEN Plugins SDK and libjbc (sleirsgoevy, bucanero). Packaging follows Apollo Save Tool. Built with the OpenOrbis toolchain, stb, libjpeg-turbo and libwebp.

- Font: Inter, under the SIL Open Font License (`assets/OFL-Inter.txt`).
- Background remover: the small [U-2-Net](https://github.com/xuebinqin/U-2-Net) by Xuebin Qin and others, Apache License 2.0 (`assets/Apache-2.0.txt`), from the file published with [rembg](https://github.com/danielgatis/rembg). Its numbers are repacked into `assets/cutout.bin`, otherwise unchanged.
- Secure connections: [Mbed TLS](https://github.com/Mbed-TLS/mbedtls), used under the Apache License 2.0.
- Trusted certificates: Mozilla's list, from [certifi](https://github.com/certifi/python-certifi), Mozilla Public License 2.0. `assets/roots.bin` is that list in a smaller form.
- Search: Wallhaven, Wikimedia Commons, Openverse and psnavatar.com. This app isn't connected with any of them, or with Sony.
