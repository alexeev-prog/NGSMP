# NGSMP — Next Generation Swag Music Player

<div align="center">
  <h3>A terminal-based music player with dynamic UI, album art rendering, and accent color extraction</h3>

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

This project a fork of [SMP by AlexandrGolan](github.com/AlexandrGolan/SwagMusicPlayer).

NGSMP is a feature-rich, terminal-native music player designed for Linux systems. It supports MP3 and WAV formats, renders album art in ASCII or block characters, extracts accent colors from covers for UI theming, and offers real-time terminal-adaptive interface rendering.

**Key features:**
- Dynamic terminal UI with split-pane layout
- Album art rendering in ANSI color (ASCII or block mode)
- Accent color extraction from album covers
- Embedded cover extraction from MP3 files (requires `ffmpeg`)
- Custom cover image support
- Playback modes: normal, repeat one, repeat all, shuffle
- Real-time volume and progress display
- Fast metadata loading (on-demand or full preload)

## Installation

### Dependencies

Install required system libraries:

```bash
sudo apt-get update
sudo apt-get install -y libasound2-dev libsndfile1-dev libmpg123-dev libtagc0-dev
```

**Optional (for embedded cover extraction):**
```bash
sudo apt-get install -y ffmpeg   # Recommended for extracting covers from MP3 files
```

### Build from Source

Clone and compile:

```bash
git clone https://github.com/alexeev-prog/NGSMP.git
cd NGSMP
make                # Build in working directory
sudo make install   # Install to /usr/local/bin/ngsmp
make clean          # Remove build artifacts
```

## Usage
To fully experience the player's features, follow these steps:

1. Create a folder
2. Place audio files in WAV or MP3 formats there
3. Place a JPG or PNG image named "cover" in the folder
4. Run the program, enter "smp" and then enter the path to the folder you created, then press Enter twice the first time at startup and the second time after messages from ALSA
5. on the arrows you can scroll through the tracks (next/previous) on the spacebar you can pause and resume the music on the q key exit

Place your audio files and optionally a cover image in a directory:

```
music/
├── cover.jpg           # Optional; used if no embedded cover exists
├── track1.mp3
├── track2.wav
└── track3.mp3
```

### Basic Command

```bash
ngsmp [OPTIONS] <music_directory>
```

### Example

```bash
ngsmp --cover ~/Pictures/custom.jpg --volume 80 ./music
```

### Command-Line Options

| Option | Description |
|--------|-------------|
| `-h, --help` | Show help message |
| `-c, --cover=PATH` | Specify custom cover image path |
| `-v, --volume=0-100` | Set initial volume (default: 70) |
| `-m, --cover-mode=MODE` | Rendering mode: `ascii` or `blocks` (default: `blocks`) |
| `-o, --only-cover` | Ignore embedded covers; use only external cover image |
| `-f, --fast` | Enable fast loading (metadata loaded on demand) |

### Cover Image Priority

1. If `--only-cover` is set: always use the custom cover specified by `--cover` (or `cover.jpg` in folder).
2. Otherwise:
   - Embedded cover from current MP3 file (if exists and `ffmpeg` is available)
   - Custom cover (`--cover` argument)
   - `cover.jpg`, `album.png`, etc. in music directory
   - No cover (fallback to placeholder)

### In-Player Controls

| Key | Action |
|-----|--------|
| `→` / `n` | Next track |
| `←` / `p` | Previous track |
| `↑` / `↓` | Volume up/down |
| `Space` | Play/Pause |
| `M` | Mute/Unmute |
| `C` | Cycle playback mode |
| `S` | Toggle shuffle |
| `R` | Redraw interface |
| `Q` | Quit |

## Technical Details

### Rendering Modes

- **Blocks (`--cover-mode=blocks`)**: Uses half-block characters (▄) with dual-color ANSI codes for smoother gradients.
- **ASCII (`--cover-mode=ascii`)**: Uses ASCII characters (`.:-=+*#%@`) for monochrome/grayscale rendering.

### Accent Color Extraction

The player analyzes the album art to extract a dominant color, which is then adjusted for optimal visibility and used to theme UI elements (borders, headers, progress bars).

### Fast vs Full Loading

- **Fast mode (`-f`)**: Loads only filename and basic metadata initially; fetches duration, tags, and covers on demand.
- **Full mode (default)**: Preloads all metadata during startup.

### Audio Backend

- **ALSA** for audio output
- **libsndfile** for WAV playback
- **mpg123** for MP3 playback
- **TagLib** for metadata reading

## Known Issues / Notes

- Terminal must support ANSI true color (24-bit color).
- `ffmpeg` is optional but required for extracting embedded album art from MP3 files.
- Very small terminals (< 80×24) will display a minimal warning interface.
- Volume and fade effects are applied in software (CPU-based).

## License

Licensed under the MIT License. See [LICENSE](LICENSE) for details.

---

<div align="center">
  <sub>Built with C, ALSA, and ANSI escape codes.</sub>
</div>
