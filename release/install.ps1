param(
  [string]$GstRoot = $env:GSTREAMER_1_0_ROOT_MSVC_X86_64
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

if (-not $GstRoot) {
  $defaultRoot = "C:\Program Files\gstreamer\1.0\msvc_x86_64"
  if (Test-Path -LiteralPath $defaultRoot) {
    $GstRoot = $defaultRoot
  } else {
    throw "GStreamer was not found. Install the 64-bit MSVC runtime and SDK, or pass -GstRoot."
  }
}

$GstRoot = $GstRoot.TrimEnd("\", "/")
$sourceDll = Join-Path $PSScriptRoot "gstalphapack.dll"
$pluginDir = Join-Path $GstRoot "lib\gstreamer-1.0"
$targetDll = Join-Path $pluginDir "gstalphapack.dll"
$gstInspect = Join-Path $GstRoot "bin\gst-inspect-1.0.exe"

if (-not (Test-Path -LiteralPath $sourceDll)) {
  throw "gstalphapack.dll must be in the same directory as install.ps1."
}
if (-not (Test-Path -LiteralPath $pluginDir)) {
  throw "GStreamer plugin directory not found: $pluginDir"
}
if (-not (Test-Path -LiteralPath $gstInspect)) {
  throw "gst-inspect-1.0.exe not found: $gstInspect"
}

try {
  Copy-Item -LiteralPath $sourceDll -Destination $targetDll -Force
} catch [System.UnauthorizedAccessException] {
  throw "Permission denied. Open PowerShell as Administrator and run install.ps1 again."
}

$env:GST_PLUGIN_PATH = $pluginDir
& $gstInspect alphapack *> $null
if ($LASTEXITCODE -ne 0) {
  throw "The DLL was copied, but GStreamer could not load alphapack. Check that the 64-bit MSVC GStreamer runtime is installed."
}

& $gstInspect alphaunpack *> $null
if ($LASTEXITCODE -ne 0) {
  throw "The DLL was copied, but GStreamer could not load alphaunpack."
}

Write-Host "gst-alphapack installed successfully:"
Write-Host "  $targetDll"
Write-Host "Verified elements: alphapack, alphaunpack"
