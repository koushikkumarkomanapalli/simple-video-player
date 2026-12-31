# Simple Video Player (GStreamer)

A small C++ video player built on GStreamer's `playbin3` element (with
fallback to `playbin`). It plays local media files and HLS (`.m3u8`) /
MPEG-DASH (`.mpd`) streams. For a stream, playbin internally uses an
adaptive demuxer element (`hlsdemux2` / `dashdemux2`) that downloads the
segments listed in the playlist/manifest and feeds them to the decoders.

## Features

- Keyboard commands on stdin: `play`, `pause`, `seek <seconds>`, `pos`,
  `quit`
- Logs startup time (play request to first PLAYING state), buffering
  percent, state changes, end-of-stream and errors
- `--headless` mode uses `fakesink` for video and audio, so the full
  decode pipeline runs without a display or sound card
- `--scripted` mode runs an automatic sequence (play, pause at 2 s, seek
  to 5 s, resume, report position, quit) for testing

## Build

Dependencies (Debian/Ubuntu):

```sh
sudo apt-get install libgstreamer1.0-dev gstreamer1.0-tools \
  gstreamer1.0-plugins-base gstreamer1.0-plugins-good \
  gstreamer1.0-plugins-bad gstreamer1.0-libav
```

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

## Run

```sh
# Local file with a window/sound (where available)
./build/simple_video_player ../test-media/sample.mp4

# Headless scripted test, local file
./build/simple_video_player --headless --scripted ../test-media/sample.mp4

# HLS / DASH over HTTP: serve the test media first, in another terminal
#   cd ../test-media && python3 -m http.server 8765
./build/simple_video_player --headless --scripted http://127.0.0.1:8765/stream.m3u8
./build/simple_video_player --headless --scripted http://127.0.0.1:8765/dash/manifest.mpd
```

Note: HLS/DASH are HTTP streaming formats; serve the playlist/manifest
over HTTP rather than opening them as local files.

## Measured results

Test media: synthetic 10 s, 640x360, 30 fps H.264 + AAC file, plus local
HLS and DASH versions of it (see `../test-media/`). Headless scripted
runs on Ubuntu 24.04, GStreamer 1.24.2. Full logs are in `results/`.

| Input | Startup to first PLAYING | Pause at | Seek | End position |
|---|---|---|---|---|
| Local MP4 file | 0.132 s | 1.870 s | to 5 s, ok | 6.501 s |
| HLS over local HTTP | 0.131 s | 1.870 s | to 5 s, ok | 6.500 s |
| MPEG-DASH over local HTTP | 0.100 s | 1.902 s | to 5 s, ok | 6.502 s |

Buffering messages (0% to 100%) were logged for both HLS and DASH,
including a second buffering cycle after the seek. Interactive stdin
commands (`pos`, `pause`, `seek 7`, `play`, `quit`) were also tested;
see `results/stdin-commands.log`.
