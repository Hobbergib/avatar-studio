# Avatar Studio 1.08: design

**Why:** 1.07 runs on a real PS4, but it was too busy, looked grainy, and switched the console off once, in a folder of screenshots.
**Order of importance:** leaves the PS4's system alone, looks clean, says little.

## What changes
1. **Wallhaven** is the fourth tab and the only place that is searched. PSN avatars, Wikimedia Commons and Openverse are gone.
2. **No large preview.** The avatar next to the profile's name is enough. Six pictures side by side fill the width.
3. **Delete:** square in the Inbox, after a question. Never a folder, never outside the Inbox. "Restore original avatar" moves to the OPTIONS list.
4. **Less text:** the bar at the bottom only names buttons nobody would guess. No tips, steps, addresses or file details.
5. **No grain:** the backdrop is an even light, and pictures are reduced by exact averages.

## The crash
A PS4 that switches itself off has crashed in its system, not in the app. The cause isn't proven. For one folder of 90 screenshots, 1.07 took memory from the system 285 times and gave it back as often, read the folder 26 times, and asked 2,433 questions about files. Other homebrew does little of this. So:
- Memory for pictures is taken once, in one piece, and kept (`src/ps4/heap.cpp`).
- Folders outside the Inbox are read once, and the folder's own entries say what is a file. The Inbox and the list of USB drives are still looked at every second.
- Each picture is opened once, and not at all if it is out of sight again before its turn.
- `tests/ps4_test.cpp` counts all of this and fails if it goes up.

## Approaches
- **Small pictures of a tab seen before:** read again every time (they blink), trust them for good (wrong after a file changes), or show them and look whether the file is still the same (picked).
- **Where to delete:** everywhere (a slip could remove a game's screenshots), or only in the app's own folder (picked).
- **Reducing pictures:** more ready-made sizes (measured: none was good enough), or averages worked out while drawing (picked, about as fast).

## Not in this version
Deleting folders, sorting, names of games for their screenshot folders.
