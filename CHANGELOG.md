# Changelog

## 2.0 — 2026-12-02

### Added

- cava spectrum visualizer integration: spawns cava, reads raw ASCII frames from a pipe, smooths levels with fast attack / slow release and falls back to a built-in animation when cava is unavailable.
- 10-band software equalizer (31 Hz – 16 kHz) with peaking biquad filters and presets: Flat, Rock, Pop, Jazz, Classical, Bass Boost, Vocal, Electronic.
- Sound settings popup (`E`): preset selection, per-band gain editing, EQ on/off, volume and mute.
- Track metadata editor (`I`) for title, artist, album, genre and year, with TagLib write support for MP3 and WAV files.
- Seek / scrub mode (`Tab`) with a live target preview, Home/End and Page Up/Page Down support.
- Mouse control: click the progress bar to seek, wheel over the progress bar to seek, wheel over the playlist to scroll, click a playlist row to play it.
- Gradient theme toggle (`T`) and a gradient frame around album art.
- Lazy loading of visible playlist metadata in fast mode.
- `--full`, `--play`, `--repeat`, `--no-cava`, `--cava-bars`, `--cava-fps`, `--no-animations`, `--no-gradient`, `--devices` and `--version` command-line options.
- Help overlay (`?` / `H`) with the complete key map.

### Fixed

- Autoplay stopped after the first track because the playing state was cleared before starting the next track.
- Repeat-one, repeat-all and shuffle transitions; a duplicate auto-advance guard.
- Playback threads were created without joining the previous thread; the playback lifecycle is now serialized.
- Pause/resume and seek position tracking; decoder position no longer fights with the wall clock.
- Mono and multichannel MP3/WAV playback; all output is converted to stereo and the ALSA rate/channel layout is negotiated per file.
- 48 kHz and mono MP3 files played at the wrong rate.
- Small embedded covers (valid images below 1000 bytes) were rejected. Cover files are now validated by magic bytes.
- Cover rendering buffer overflows and distorted aspect ratios; box sampling, center cropping and automatic brightness lift were added.
- Embedded cover extraction now uses fork/exec instead of shell command interpolation.
- Metadata duration double free in the fallback decoder.
- Terminal sizes below the minimum were not detected after a resize.
- Text overflow in headers, track info, status and footer on narrow terminals.
- Help and popup overlays left remnants of the previous screen; popups now clear their area completely.
- Arrow keys and Esc were indistinguishable from typed letters; dedicated key codes were introduced for the metadata editor.
- `R` in the equalizer popup conflicted with preset/band navigation.

### Changed

- Fast metadata loading is now the default; `--full` restores up-front preloading.
- Progress updates run at 20 Hz and the visualizer at about 30 fps.
- Gradient colors are computed through a cached 65-entry LUT.
- Visualizer cells share one color escape per column.
- Cover art and accent colors are cached by path, size and mode.
- The interface is redrawn in place without clearing the screen between frames; stdout uses a 64 KiB buffer.
- Volume and fades use smooth ramps; the equalizer resets filter state on seek.
- The old interactive “press any key” startup step was removed.

### Previous history

- `fd6e3ce` add embedded covers, update ui, add more track info
- `e45ff63` move from old repo
- `3f94750` Initial commit
