# Avatar Studio 1.07: design

**Why:** find and make a picture without leaving the couch: search, cut out, put something behind it, draw, add stickers. And no flicker when moving through the menus.
**Order of importance:** keeps starting on a real PS4, looks the same, simple by default.

## What it does
1. **Online** is the fourth source. An on-screen keyboard, a grid of results like any folder, X opens one in the editor.
   - Pictures: Wallhaven, then Wikimedia Commons, then Openverse. The next one is asked only when one finds nothing or can't be reached.
   - PSN avatars: only those that are free on the store, listed by psnavatar.com.
2. **Remove background** runs on the PS4. The see-through copy goes to the Inbox at the picture's own size. A row in the editor, also for stickers.
3. **Backgrounds:** 12 landscapes and 12 patterns, painted by `tools/make_scenes.py`, next to the plain colours.
4. **Advanced options** (off by default, remembered) adds Draw, Add a sticker and Layers. Main picture, stickers and drawings are one stack, 24 at most.
5. **Motion:** what leaves fades out, what comes slides and fades in, and text that stays the same stands still.

## Approaches
- **Search:** Google's service for apps takes no new customers and ends on January 1, 2027. Reading its pages would break often and isn't allowed. Services that need no key were picked, so there is nothing to set up.
- **Paid PSN avatars:** left out. The picture is the product.
- **Remover:** an online service (needs a key, uploads the picture), colour-based cutting (poor on photos), or a small network on the console (picked: U-2-Net small, 4.4 MB, about 0.4 s on the computer used here).
- **Secure connections:** the PS4's own web library (one more system library to load by hand; a missing one is what stopped version 1.04), or Mbed TLS inside the app over the network library that is already loaded (picked).

## Rules
- No new system library. `tools/ps4_functions.txt` lists the functions a PS4 is known to have; the build stops if the program needs another.
- Nothing about the network happens before the first search, so a problem there can't keep the app from opening.
- Certificates, names and dates are always checked. No way to turn that off.
- Limits of the services are respected: small pages, answers remembered, no pretending to be a browser.
- Only changed parts of the screen are painted, and nothing slow runs between two frames.

## Not in this version
Text on pictures, paid avatars, uploading, signing in anywhere, moving pictures.
