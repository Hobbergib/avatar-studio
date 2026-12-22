# Avatar Studio: design

**Why:** change a PS4 profile picture from the couch, from any image, without a PC tool.
**Target:** firmware 14.02 with GoldHEN. Delivered as an installable .pkg.

## What it does
1. **Pick.** Three sources (L1/R1): Inbox (`/data/avatars`, filled through GoldHEN's FTP on port 2121), USB, Internal. Thumbnail grid with folders. New files appear by themselves; half-uploaded files are not opened.
2. **Edit.** Sticks move and zoom inside a square crop. Rotate by quarter turns, flip, brightness, contrast, saturation, black and white, shape (square, rounded, circle), background colour. Undo and reset.
3. **Apply.** Preview at the real sizes, confirm, write. Then say that a sign-out may be needed.

- Converts JPG, PNG, WebP, BMP, GIF (first frame) automatically, honouring phone rotation.
- Works on any local profile; triangle switches profile.
- The original avatar is backed up before the first change and can be restored with square.
- Nothing in the profile folder other than the avatar/picture files changes content.

## Non-goals
FTP client, drawing, text, stickers, changing the picture on PSN, editing profile names.

## Anti-goals
Laggy menus; a lost original avatar; half-written profile folders; unclear errors.

## Approaches
- **Native C++ app with OpenOrbis (picked):** on-console interface, one .pkg.
- Phone web page served by the PS4: easier to build, but loses the on-console interface.
- GoldHEN plugin: not suited to a full app.

## Avatar format (from PS4 Profile Studio, MIT)
`/system_data/priv/cache/profile/0x<USERID>/`: `avatar{64,128,260,440}.dds` and `picture{64,128,260,440}.dds` (DXT5, no mipmaps), `avatar440.png`, `picture.png`. `version.json` is never touched. `online.json` is rewritten with identical bytes, which makes the console re-read the profile.

## Look
A portrait studio: a deep slate-teal painted backdrop with one soft pool of light, tungsten-yellow as the only accent (focus), Bricolage Grotesque for titles, Atkinson Hyperlegible Next for everything else. The large portrait on the left "tries on" whatever picture is focused.

## Change avatar in the PS4 menu (added by the user later)
Needs code loaded into SceShellUI. GoldHEN's SDK has a call for that (`sys_sdk_proc_prx_load`), but the 14.02 class and page names for the avatar page are unknown.
- Stage 1 (this build): a read-only report that lists menu names mentioning avatars or profiles.
- Stage 2 (after the report): a ShellUI module hooking that entry to open this app. Not in this build.
