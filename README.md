# NGSMP — Next Generation Swag Music Player

<div align="center">
  <h3>A terminal-based music player with dynamic UI, album art rendering, accent color extraction, a 10-band equalizer and a cava spectrum visualizer</h3>

  <img src="https://img.shields.io/github/languages/top/alexeev-prog/NGSMP?style=flat-square" alt="Top Language">
  <img src="https://img.shields.io/github/languages/count/alexeev-prog/NGSMP?style=flat-square" alt="Language Count">
  <img src="https://img.shields.io/github/license/alexeev-prog/NGSMP?style=flat-square" alt="License">
  <img src="https://img.shields.io/github/issues/alexeev-prog/NGSMP?style=flat-square" alt="Issues">
  <a href="https://github.com/alexeev-prog/NGSMP/stargazers">
    <img src="https://img.shields.io/github/stars/alexeev-prog/NGSMP?style=flat-square&logo=github" alt="Stars">
  </a>
  <img src="https://img.shields.io/github/last-commit/alexeev-prog/NGSMP?style=flat-square" alt="Last Commit">
  <img src="https://img.shields.io/github/contributors/alexeev-prog/NGSMP?style=flat-square" alt="Contributors">
</div>

<br>

<div align="center">
  <img src="https://raw.githubusercontent.com/alexeev-prog/NGSMP/main/docs/pallet-0.png" width="800" alt="UI Preview">
</div>

<div align="center">
  <img src="https://raw.githubusercontent.com/alexeev-prog/NGSMP/main/docs/image.png" width="600" alt="Screenshot">
</div>

This project is a fork of [SMP by AlexandrGolan](https://github.com/AlexandrGolan/SwagMusicPlayer).

NGSMP is a terminal-native music player for Linux. It supports MP3 and WAV, renders album art in true-color half-blocks or ASCII, extracts the accent color from the current cover, visualizes the spectrum with [cava](https://github.com/karlstav/cava), and provides a real-time audio equalizer with presets — all inside the terminal.

**Key features:**

- Split-pane adaptive terminal UI with gradients and smooth animations
- Album art rendering in ANSI true color (blocks or ASCII), aspect-correct cropping and automatic brightness lift for dark covers
- Cover cache: rendered art and accent colors are cached per path, size and mode
- Accent color extraction from album covers (dominant-hue detection)
- Embedded cover extraction from MP3 files (requires `ffmpeg`)
- Custom cover image support and folder cover detection
- cava spectrum visualizer integrated through a raw pipe (optional)
- 10-band software equalizer (31 Hz – 16 kHz) with presets: Flat, Rock, Pop, Jazz, Classical, Bass Boost, Vocal, Electronic
- Sound settings popup: preset selection, per-band gain editing, EQ on/off, volume and mute
- Track metadata editor: title, artist, album, genre and year written through TagLib (MP3 and WAV)
- Seek mode with a visible scrub preview and mouse control: click the progress bar to seek, wheel to seek or scroll the playlist
- Playback modes: normal, repeat one, repeat all, shuffle; autoplay option
- Fast startup with on-demand metadata loading and lazy loading of visible playlist rows (`--full` preloads everything)
- Smooth volume ramps, fade-in/fade-out and click-free EQ/volume changes
- 20 Hz progress updates, ~30 fps visualizer, cached gradient palette

## Installation

### Dependencies

Install the required system libraries:

```bash
sudo apt-get update
sudo apt-get install -y libasound2-dev libsndfile1-dev libmpg123-dev libtagc0-dev
```

**Optional:**

```bash
sudo apt-get install -y ffmpeg   # extract embedded covers from MP3 files
sudo apt-get install -y cava     # spectrum visualizer
```

### Build from Source

```bash
git clone https://github.com/alexeev-prog/NGSMP.git
cd NGSMP
make                # build in the working directory
sudo make install   # install to /usr/local/bin/ngsmp
make clean          # remove build artifacts
```

## Usage

Put your audio files and an optional cover image in a directory:

```
music/
├── cover.jpg           # optional; used when no embedded cover exists
├── track1.mp3
├── track2.wav
└── track3.mp3
```

Then run:

```bash
ngsmp ./music
```

The player starts immediately; no extra key presses are needed after startup.

### Command-Line Options

| Option | Description |
|--------|-------------|
| `-h, --help` | Show help message |
| `-V, --version` | Show version |
| `-c, --cover=PATH` | Custom cover image path |
| `-v, --volume=0-100` | Initial volume (default: 60) |
| `-m, --cover-mode=MODE` | Cover rendering: `ascii` or `blocks` (default: `blocks`) |
| `-o, --only-cover` | Ignore embedded covers; use external cover files only |
| `-f, --fast` | Load metadata on demand (default) |
| `--full` | Preload all metadata at startup |
| `-a, --play` | Start playback immediately |
| `-r, --repeat=MODE` | Initial mode: `normal`, `one`, `all`, `shuffle` |
| `--no-cava` | Disable the cava visualizer (built-in animation still works) |
| `--cava-bars=N` | Number of visualizer bars (default: 48) |
| `--cava-fps=N` | Visualizer frame rate (default: 60) |
| `--no-animations` | Disable title marquee and animated visualizer |
| `--no-gradient` | Disable gradient colors |
| `--devices` | List audio devices and exit |

### Examples

```bash
ngsmp --play --repeat=all ~/Music
ngsmp --cover ~/Pictures/custom.jpg --volume 80 ./music
ngsmp --full ~/Music          # preload tags for a large library
ngsmp --cover-mode=ascii --no-animations ~/Music
```

### Cover Image Priority

1. If `--only-cover` is set: the custom `--cover` image, then a cover file in the music directory.
2. Otherwise:
   - Embedded cover from the current MP3 file (if `ffmpeg` is available)
   - Custom cover (`--cover`)
   - `cover.jpg`, `album.png`, `folder.jpg`, etc. in the music directory
   - No cover

## Controls

| Key | Action |
|-----|--------|
| `Space` / `Enter` | Play / pause |
| `←` / `→` | Previous / next track |
| `↑` / `↓` | Volume ±5% |
| `+` / `-` | Volume ±1% |
| `Page Up` / `Page Down` | Volume ±10% |
| `,` / `.` | Seek −5 / +5 seconds |
| `Tab` | Enter seek mode |
| `M` | Mute / unmute |
| `C` | Cycle playback mode |
| `S` | Toggle shuffle |
| `E` | Sound settings / equalizer popup |
| `I` | Edit metadata of the current track |
| `V` | Toggle the cava visualizer |
| `T` | Toggle gradient colors |
| `Home` / `End` or `g` / `G` | First / last track |
| `?` / `H` | Toggle help |
| `R` | Redraw the interface |
| `Q` | Quit |

### Seek Mode

Press `Tab` to enter scrub mode. The progress bar shows the target position and the `SEEK` label.

| Key | Action |
|-----|--------|
| `←` / `→` or `,` / `.` | −5 / +5 seconds |
| `Page Up` / `Page Down` | +30 / −30 seconds |
| `Home` / `End` | Start / end of the track |
| `Enter` / `Space` / `Tab` | Apply |
| `Esc` | Cancel |

### Mouse

Mouse support is enabled through SGR mouse reporting in modern terminals.

- Click the progress bar to seek to that position.
- Mouse wheel over the progress bar seeks ±5 seconds.
- Mouse wheel over the playlist scrolls the list without changing the current track.
- Click a playlist row to play that track.
- Mouse wheel elsewhere changes the volume.

### Sound Settings / Equalizer (`E`)

- `Tab` — switch between Preset, Bands and Volume sections
- `←` / `→` — select preset or band
- `↑` / `↓` — adjust gain by ±1 dB (in the Bands section)
- `Page Up` / `Page Down` — adjust gain by ±3 dB
- `X` — toggle the equalizer
- `0` — reset to Flat
- `M` — mute
- `E` / `Esc` — close

### Metadata Editor (`I`)

- `←` / `→` — move the text cursor
- `↑` / `↓` or `Tab` — switch fields
- `Home` / `End` — jump to the start / end of the field
- `Backspace` / `Delete` — delete characters
- `Enter` — save tags and reload the track
- `Esc` — cancel

Metadata is written with TagLib. Both MP3 and WAV files are supported.

## Technical Details

### Rendering

- **Blocks (`--cover-mode=blocks`)**: half-block characters (`▄`) with independent foreground and background true-color ANSI codes.
- **ASCII (`--cover-mode=ascii`)**: an ASCII luminance ramp (` .:-=+*#%@`) with optional true color.
- Covers are cropped to fill the target box without distortion, sampled with a box filter for smooth downscaling, and brightened automatically when the source image is too dark.
- Rendered art and accent colors are cached by path, size and mode; switching back to a track is instant.

### Audio

- ALSA output, libsndfile for WAV decoding and mpg123 for MP3 decoding.
- All decoded audio is converted to stereo; mono and multichannel sources are downmixed safely.
- Per-file sample rate and channel layout are negotiated with ALSA.
- Software volume with a short smoothing ramp, fade-in/fade-out, and clipping protection.
- 10-band peaking biquad equalizer applied before volume and fades. Coefficients are recalculated when the sample rate or gain changes; filter state is reset on seek to avoid artifacts.
- Pause keeps the decoder position; seek uses absolute sample offsets for both WAV and MP3.

### Visualizer

The player starts `cava` with a generated raw-ASCII configuration, reads frames from a pipe and smooths bar levels with fast attack and slow release. If cava is unavailable, a built-in time-based spectrum animation is used.

### UI Performance

- The interface is redrawn in place without clearing the screen between frames.
- Gradient colors are precomputed in a 65-entry LUT and reused for every cell.
- Visualizer rows set the color once per column instead of once per cell.
- Progress is refreshed at 20 Hz; the visualizer runs at about 30 fps.
- Cover rendering and accent extraction are cached; visible playlist metadata is loaded lazily in small batches.
- Metadata loading is fast by default (`--full` disables lazy loading).

### Fast vs Full Loading

- **Fast (default)**: only file names and basic file information are read at startup; tags and durations are loaded for the current track and for visible playlist rows on demand.
- **Full (`--full`)**: all tags and durations are preloaded before the interface appears.

## Known Issues / Notes

- The terminal must support ANSI true color (24-bit color).
- `ffmpeg` is optional but required to extract embedded album art from MP3 files.
- `cava` requires a running audio server (PulseAudio/PipeWire) to capture the system output.
- Very small terminals (below 80×24) show a minimal warning interface.
- Volume, fades and equalization are applied in software (CPU-based).
- Supported audio containers: MP3 and WAV.

## License

Licensed under the MIT License. See [LICENSE](LICENSE) for details.

---

<div align="center">
  <sub>Built with C, ALSA, and ANSI escape codes.</sub>
</div>
