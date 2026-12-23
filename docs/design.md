# How Avatar Studio is designed

- **Why:** change a PS4 profile picture from the couch, with any image, without a computer.
- **Target:** firmware 14.02 with GoldHEN, as one installable package.
- **Order of importance:** leaves the PS4's system alone, never loses the original avatar, looks clean, says little.

## How it works

1. **Pick.** Four tabs: Inbox (`/data/avatars`), USB, Internal and Wallhaven. New files in the Inbox appear by themselves, and half-copied ones aren't opened.
2. **Edit.** Move and zoom inside a square, turn, mirror, colours, shape, background. Removing a background runs on the console, with a small neural network. Drawing, stickers and layers are behind Advanced options, which is off at first and remembered.
3. **Set.** A preview at the real sizes, then the avatar files are written. The original is backed up before the first change.

## Rules

- No system library beyond those known to load, and no system function that isn't in `tools/ps4_functions.txt`. The build stops otherwise.
- Memory for pictures is taken from the system once and kept. Folders outside the Inbox are read once when opened, and each picture is opened once.
- Nothing about the network happens before the first search, so a problem there can't keep the app from opening. Certificates, names and dates are always checked.
- Nothing slow runs between two frames, and only the parts of the screen that change are painted.
- What changes on screen slides or fades, and text that stays the same stands still. `tests/motion_test.cpp` watches every frame for this.
- Files are deleted only in the Inbox, and only after a question.
- Third-party code is fetched at fixed versions by `tools/fetch_deps.sh`, never kept here.

## Decisions

| Question | Chosen | Instead of |
|---|---|---|
| Where it runs | A native app | A web page served by the PS4 (nothing on the TV), a GoldHEN plugin (not suited to a full app) |
| Search | Wallhaven, which needs no key | Google (its service for apps takes no new customers, and reading its pages isn't allowed), PSN avatar sites (didn't work properly) |
| Removing backgrounds | A small network on the console | An online service (needs a key, uploads the picture), cutting by colour (poor on photos) |
| Secure connections | Mbed TLS inside the app | The PS4's own web library (one more system library; a missing one stopped a test version) |
| Making pictures smaller | Exact averages, worked out while drawing | Ready-made smaller copies (looked rough) |

## The avatar files

From PS4 Profile Studio. The folder is `/system_data/priv/cache/profile/0x<user>/`:

- `avatar` and `picture`, each as `64`, `128`, `260` and `440.dds` (DXT5, no smaller copies inside)
- `avatar440.png` and `picture.png`
- `online.json` is written again with the same bytes, which makes the console read the profile again. `version.json` is never touched.

## The crash in a folder of screenshots

Test version 1.07 switched a PS4 off once, on entering a folder of screenshots. A console that switches itself off has crashed in its system, not in the app. The cause isn't proven.

For one folder of 90 screenshots, it took memory from the system 285 times and gave it back as often, read the folder 26 times and asked 2,433 questions about files. Other homebrew does little of this. The release takes its memory once (`src/ps4/heap.cpp`), reads such a folder once and opens each picture once. `tests/ps4_test.cpp` counts all of this and fails if it goes up.

## Opening it from Change avatar

The PS4's own menu can't be extended by a normal package. It takes code loaded into the menu program, written against the names 14.02 uses inside it, and those aren't published.

OPTIONS, then Save menu report, looks them up. It writes `/data/avatars/menu-report.txt`, reads the menu files only and changes nothing. A later version could use the report to add an entry to that menu.

## What has been tested

- **On a computer:** every image format, damaged files, the avatar files (read back by a second program), interrupted and failed writes, every screen and every change between screens, layers, pens, the background remover (compared with the official program for the same network), secure connections (wrong names, wrong dates, unknown certificates, garbled answers, lost and stalled connections), and the PS4 program against stand-ins for the system calls. All but the last also ran with memory checks, and the whole-app tests with a check for races between threads.
- **In the shadPS4 emulator:** opening, a folder of 244 large screenshots, deleting, searching Wallhaven for real, editing, setting an avatar and restoring the original. The emulator is more forgiving than a console, so `tools/check_programs.py` checks what it can't.
- **On a real PS4,** 14.02 with GoldHEN: the app runs. That was test version 1.08. The first release, 1.0, adds the fixes from a code review, tested only on a computer and in the emulator. Whether the crash above is gone, and what the menu report finds, isn't confirmed.

## Folders

| Folder | |
|---|---|
| `src/core` | Decoding, editing, layers, pens, the background remover, search answers, the avatar files, backups, folder listing |
| `src/net` | Secure web requests |
| `src/ui` | Renderer, motion and screens |
| `src/ps4` | Display, controller, memory, network, sandbox access, menu report |
| `assets` | Fonts, backgrounds, the remover's network, trusted certificates |
| `tools` | Fetches the dependencies, makes the assets and the icon, checks the package |
| `tests` | Everything `make test` runs |

## Left out

Text on pictures, paid avatars, uploading, signing in anywhere, moving pictures, deleting folders, sorting, names of games for their screenshot folders.
