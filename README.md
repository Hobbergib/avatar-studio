<img src="docs/icon.png" width="96" alt="">

# Avatar Studio

Change your PS4 profile picture on the console itself, with any picture you like. Runs on firmware 14.02 with GoldHEN. Other versions haven't been tried.

![Picking a picture, a new background, drawing, and the preview](docs/screens.jpg)

## Install

1. Download the zip from the [latest release](https://github.com/Hobbergib/avatar-studio/releases/latest) and unzip it.
2. Copy `avatar-studio.pkg` to the top folder of a USB drive (exFAT or FAT32) and plug it into the PS4.
3. Load GoldHEN.
4. Open Settings, Debug Settings, Game, Package Installer, and choose the file.
5. Open Avatar Studio from the home screen.

To update, install the new version over the old one.

## Use

Pick a picture, change what you like, check the preview, set it.

| Tab | |
|---|---|
| Inbox | The folder `/data/avatars`. Pictures whose background you remove are saved here. Square deletes a picture. With GoldHEN's FTP server on (port 2121), pictures you copy here from a phone or computer appear by themselves. |
| USB | Any folder on a drive formatted as exFAT or FAT32. |
| Internal | `/data` and your screenshots. |
| Wallhaven | Searches [wallhaven.cc](https://wallhaven.cc), only pictures marked safe for work. No account needed. |

JPG, PNG, WebP, BMP and GIF files work. An animation gives its first frame.

In the editor, the left stick moves the picture, the right stick zooms, and the directional buttons change the rest.

- **Remove background** cuts out the subject on the PS4 itself; nothing is uploaded. It works best with one clear subject.
- **Background** offers plain colours, 12 landscapes and 12 patterns.
- **Advanced options** adds drawing with five pens and an eraser, other pictures as stickers, and layers to move forward or back.

## Good to know

- The picture changes on this console only. Other people on PSN don't see it, and signing in to PSN can bring the old one back.
- If the old picture still shows, sign out of the profile and back in, or restart the PS4.
- To go back, press OPTIONS on the first screen, then Restore original avatar. The app saves it in `/data/avatars/backup` before the first change.
- Many pictures on Wallhaven belong to someone. That's fine for your own profile, but check before you publish them elsewhere.
- Version 1.07 switched a PS4 off once, on entering a folder of screenshots. The cause isn't proven, but 1.08 [handles such folders far more gently](docs/design.md#the-crash-in-a-folder-of-screenshots).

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

The package is written to `build/avatar-studio.pkg`, and the tests save a picture of every screen in `build/shots`. [How it is designed](docs/design.md) covers the decisions, the folders and what has been tested.

## Thanks

Avatar file format from PS4 Profile Studio. Sandbox access from the GoldHEN Plugins SDK and libjbc (sleirsgoevy, bucanero). Packaging follows Apollo Save Tool. Built with the OpenOrbis toolchain.

The app contains these. Their licences are in the folder [licenses](licenses).

- [Inter](https://github.com/rsms/inter), the font. SIL Open Font License.
- The small [U-2-Net](https://github.com/xuebinqin/U-2-Net) by Xuebin Qin and others, for removing backgrounds. Apache License 2.0. The file is the one published with [rembg](https://github.com/danielgatis/rembg), with its numbers repacked and otherwise unchanged.
- [Mbed TLS](https://github.com/Mbed-TLS/mbedtls) for secure connections, used under the Apache License 2.0.
- [libjpeg-turbo](https://github.com/libjpeg-turbo/libjpeg-turbo), [libwebp](https://github.com/webmproject/libwebp), [stb](https://github.com/nothings/stb) and [musl](https://github.com/OpenOrbis/musl). This software is based in part on the work of the Independent JPEG Group.
- Mozilla's list of trusted certificates, from [certifi](https://github.com/certifi/python-certifi), in a smaller form. Mozilla Public License 2.0.

The photos in the picture above are free to use: the cat by Stefan van der Walt and the coffee by Rachel Michetti (CC0), the rocket by SpaceX and the galaxies by NASA (public domain). This app isn't connected with Wallhaven or Sony.
