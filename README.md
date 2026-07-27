# gst-alphapack

GStreamer plugin for stacked-alpha transparent video over SRT.

| Element | In | Out | Use case |
|---|---|---|---|
| `alphapack` | RGBA/BGRA/ARGB/ABGR or AYUV/VUYA (W×H) | RGB/RGBA or Y444 (W×2H) | Single-stream / double-tall encode |
| `alphaunpack` | RGB/RGBA or Y444 (W×2H) | RGBA or AYUV/VUYA (W×H) | Decode double-tall back to alpha video |

---
This Project was made with the help of AI, we have run multiple tests and are continuing to test to make sure it is Production ready.
## Wire formats

### RGB/RGBA Stack
```
┌──────────────────────┐  ▲
│   RGB colour (W×H)   │  │
├──────────────────────┤  2H
│   Alpha grey (W×H)   │  │
└──────────────────────┘  ▼
```

### YUV Stack
```
┌──────────────────────┐  ▲
│   YUV colour (W×H)   │  │
├──────────────────────┤  2H
│   Alpha in Y (W×H)   │  │
│   U/V = 128 neutral  │  │
└──────────────────────┘  ▼
```

One SRT stream. Standard H.264/H.265 encoders see an ordinary double-height
video frame. Only an `alphaunpack` receiver reconstructs the alpha video; any
other decoder just sees a taller video. The YUV stack is preferred for NDI and
hardware encoder paths because it avoids unnecessary RGB round-trips.

## Build

### Downloadable Windows release

For the easiest Windows installation, download the
`gst-alphapack-v1.2.0-windows-x64.zip` asset from the
[GitHub Releases page](https://github.com/CLOUDflex-broadcast/gst-alphapack/releases).
Extract it and follow the included `README-WINDOWS.md`.

### Prerequisites (Ubuntu/Debian)
```bash
sudo apt install \
  libgstreamer1.0-dev \
  libgstreamer-plugins-base1.0-dev \
  meson ninja-build pkg-config
```

### Meson (recommended)
```bash
meson setup build
ninja -C build
sudo ninja -C build install
```

### CMake (fallback / Windows)
```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
sudo cmake --install build
```

### Windows with GStreamer SDK
```powershell
$env:GSTREAMER_1_0_ROOT_MSVC_X86_64 = "C:\Program Files\gstreamer\1.0\msvc_x86_64"
cmake -S . -B build -G "Visual Studio 17 2022"
cmake --build build --config Release
# Copy build\Release\gstalphapack.dll to:
# %GSTREAMER_1_0_ROOT_MSVC_X86_64%\lib\gstreamer-1.0\
```

Quick local test without install:
```powershell
$env:GST_PLUGIN_PATH = "$PWD\build\Release"
& "$env:GSTREAMER_1_0_ROOT_MSVC_X86_64\bin\gst-inspect-1.0.exe" alphapack
```

### Verify
```bash
gst-inspect-1.0 alphapack
gst-inspect-1.0 alphaunpack
```

---

## Pipelines

### Single-stream encode (NDI → SRT)
```bash
gst-launch-1.0 \
  ndisrc ndi-name="MY_SOURCE" ! videoconvert ! video/x-raw,format=RGBA ! \
  alphapack ! video/x-raw,format=RGB ! videoconvert ! video/x-raw,format=I420 ! \
  x264enc tune=zerolatency bitrate=8000 key-int-max=30 ! \
  video/x-h264,profile=high ! mpegtsmux ! \
  srtsink uri="srt://0.0.0.0:5000?mode=listener" latency=120
```

With NVIDIA GPU:
```bash
gst-launch-1.0 \
  ndisrc ndi-name="MY_SOURCE" ! videoconvert ! video/x-raw,format=RGBA ! \
  alphapack ! video/x-raw,format=RGBA ! cudaupload ! \
  nvh264enc bitrate=8000 preset=low-latency-hq ! \
  video/x-h264,profile=high ! mpegtsmux ! \
  srtsink uri="srt://0.0.0.0:5000?mode=listener" latency=120
```

If you are using CPU conversion (`videoconvert`) before x264/x265, force RGB output:
```bash
... ! alphapack ! video/x-raw,format=RGB ! videoconvert ! video/x-raw,format=I420 ! ...
```

### Single-stream decode (SRT → RGBA NDI)
```bash
gst-launch-1.0 \
  srtsrc uri="srt://HOST:5000" latency=120 ! \
  tsdemux ! h264parse ! avdec_h264 ! videoconvert ! video/x-raw,format=RGB ! \
  alphaunpack ! video/x-raw,format=RGBA ! \
  ndisink ndi-name="Alpha Out"
```

### YUV-native single-stream (AYUV/VUYA → Y444 pack)
```bash
gst-launch-1.0 \
  videotestsrc is-live=true pattern=ball ! videoconvert ! \
  video/x-raw,format=AYUV,width=1280,height=720,framerate=30/1 ! \
  alphapack ! \
  x264enc tune=zerolatency speed-preset=ultrafast bitrate=8000 ! video/x-h264,profile=high-4:4:4 ! \
  h264parse ! mpegtsmux ! \
  srtsink uri="srt://0.0.0.0:5000?mode=listener" latency=120

# Decode side
gst-launch-1.0 \
  srtsrc uri="srt://HOST:5000" latency=120 ! \
  tsdemux ! h264parse ! avdec_h264 ! \
  alphaunpack ! \
  videoconvert ! autovideosink
```

### Recommended 1080p60 stacked YUV + NVENC path
This keeps the stacker CPU-side but avoids CPU `videoconvert` before encoding by uploading
the packed `Y444` frame directly into NVENC.

```powershell
$env:GST_PLUGIN_PATH = "D:\DEV\ByteHive\AlphaPlugins\build\Release"
$gst = "$env:GSTREAMER_1_0_ROOT_MSVC_X86_64\bin\gst-launch-1.0.exe"

& $gst -e -v `
  videotestsrc is-live=true pattern=black ! `
  video/x-raw,format=AYUV,width=1920,height=1080,framerate=60/1 ! `
  alphapack ! `
  queue max-size-buffers=6 max-size-time=0 max-size-bytes=0 leaky=downstream ! `
  cudaupload ! `
  nvh264enc preset=low-latency-hq bitrate=30000 rc-mode=cbr zerolatency=true ! `
  h264parse config-interval=-1 ! mpegtsmux ! `
  srtsink uri="srt://:5000?mode=listener" latency=120
```

### NDI alpha over SRT round-trip
Sender: NDI source to stacked YUV over SRT.

```bat
set GSTREAMER_1_0_ROOT_MSVC_X86_64=C:\Program Files\gstreamer\1.0\msvc_x86_64
set GST_PLUGIN_PATH=D:\DEV\ByteHive\AlphaPlugins\build\Release
set GST=C:\Program Files\gstreamer\1.0\msvc_x86_64\bin\gst-launch-1.0.exe

"%GST%" -e -v ndisrc ndi-name="JONAS-LAPTOP (vMix - Output 1)" ! ndisrcdemux name=demux demux.video ! queue ! videoconvert ! video/x-raw,format=AYUV ! alphapack ! queue max-size-buffers=6 max-size-time=0 max-size-bytes=0 leaky=downstream ! cudaupload ! nvh264enc preset=low-latency-hq bitrate=30000 rc-mode=cbr zerolatency=true ! h264parse config-interval=-1 ! mpegtsmux ! srtsink uri="srt://:5000?mode=listener" latency=120 demux.audio ! queue ! fakesink
```

Receiver: SRT caller back to NDI with alpha.

```bat
set GSTREAMER_1_0_ROOT_MSVC_X86_64=C:\Program Files\gstreamer\1.0\msvc_x86_64
set GST_PLUGIN_PATH=D:\DEV\ByteHive\AlphaPlugins\build\Release
set GST=C:\Program Files\gstreamer\1.0\msvc_x86_64\bin\gst-launch-1.0.exe

"%GST%" -e -v srtsrc uri="srt://127.0.0.1:5000?mode=caller" latency=120 ! tsdemux ! h264parse ! avdec_h264 ! alphaunpack ! videoconvert ! video/x-raw,format=BGRA ! ndisink ndi-name="Alpha Return"
```

### Test without NDI
```bash
# Single-stream round-trip to file
gst-launch-1.0 \
  videotestsrc pattern=ball ! \
  video/x-raw,format=RGBA,width=1920,height=1080,framerate=30/1 ! \
  alphapack ! video/x-raw,format=RGB ! videoconvert ! video/x-raw,format=I420 ! \
  x264enc tune=zerolatency ! mp4mux ! \
  filesink location=packed.mp4

# Verify: packed.mp4 will be 1920×2160 RGB

gst-launch-1.0 \
  filesrc location=packed.mp4 ! qtdemux ! avdec_h264 ! videoconvert ! video/x-raw,format=RGB ! \
  alphaunpack ! video/x-raw,format=RGBA ! \
  videoconvert ! autovideosink

```

---

## Notes

- Input format: `RGBA`, `BGRA`, `ARGB`, `ABGR`, `AYUV`, and `VUYA` are accepted by `alphapack`; caps select the RGB or YUV packing path
- Both elements are zero-latency, zero-buffering — they add no frames of delay
- Thread safety: GStreamer handles locking; elements are stateless per-frame
