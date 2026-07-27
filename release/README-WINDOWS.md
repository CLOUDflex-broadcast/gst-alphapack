# gst-alphapack for Windows x64

This package contains the 64-bit GStreamer plugin with the `alphapack` and
`alphaunpack` elements.

## Requirements

- Windows 10 or newer, 64-bit
- The 64-bit **MSVC** GStreamer runtime

Install GStreamer to its default location, or set
`GSTREAMER_1_0_ROOT_MSVC_X86_64` to the installation directory.

## Install

1. Extract the entire ZIP.
2. Open PowerShell as Administrator in the extracted folder.
3. Run:

   ```powershell
   powershell -ExecutionPolicy Bypass -File .\install.ps1
   ```

For a non-default GStreamer location:

```powershell
powershell -ExecutionPolicy Bypass -File .\install.ps1 -GstRoot "D:\gstreamer\1.0\msvc_x86_64"
```

## Manual install

Copy `gstalphapack.dll` to:

```text
<GStreamer root>\lib\gstreamer-1.0\
```

## Verify

```powershell
& "$env:GSTREAMER_1_0_ROOT_MSVC_X86_64\bin\gst-inspect-1.0.exe" alphapack
& "$env:GSTREAMER_1_0_ROOT_MSVC_X86_64\bin\gst-inspect-1.0.exe" alphaunpack
```

Project and source code:
https://github.com/CLOUDflex-broadcast/gst-alphapack
