# Avatar Studio plan

**Goal:** an installable .pkg implementing the design doc.
**Architecture:** portable C++17 core (decode, edit, DDS, profile store, listing) and UI (software renderer with per-tile change detection) behind a small platform interface. Two platforms: PS4 (sceVideoOut, scePad) and a headless host used for tests and screenshots.
**Spec:** `docs/superpowers/specs/2026-12-22-avatar-studio-design.md`

## Global constraints
- No exceptions or RTTI in our code; decode and file work never on the UI thread.
- Threads get an explicit 1 MB stack. Assets are embedded in the executable, since `/app0` is unreachable once out of the sandbox.
- Third-party code is fetched at pinned versions by `tools/fetch_deps.sh`, never committed.

## Review focus
1. File still uploading: shown as "Receiving", never opened. (files)
2. Damaged, mislabelled or huge image: clear message, no crash. (decode)
3. Disk full or write error while applying: old avatar stays intact. (store)
4. USB pulled while browsing or editing: returns to a sensible screen. (files, app)
5. Console replaced the avatar since our last change: backup is refreshed first. (store)

## Tasks
- [x] 1. Decode: JPEG (scaled), PNG/BMP/GIF, WebP incl. animated, EXIF. Tests on generated files, checked against Pillow.
- [x] 2. Edit + DDS: crop maths, colour, shapes, DXT5. Tests decode our DDS with Pillow and compare.
- [x] 3. Profile store: list, backup, apply, restore, failure injection.
- [x] 4. File listing: sources, filters, stability check.
- [x] 5. Renderer and fonts; tile diff verified against full redraw.
- [x] 6. Screens; scripted headless run with screenshots of every state.
- [x] 7. PS4 platform, sandbox access, menu report, .pkg build.
- [ ] 8. Run the real executable in a PS4 emulator; validate the .pkg. (Package validated. The emulator was not run; `make test-ps4` drives the PS4 program against stand-ins instead.)
