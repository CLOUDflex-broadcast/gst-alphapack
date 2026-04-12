param(
  [string]$GstRoot = $env:GSTREAMER_1_0_ROOT_MSVC_X86_64,
  [string]$PluginPath = "$PSScriptRoot\build\Release",
  [switch]$RunSrt
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

if (-not $GstRoot) {
  throw "GSTREAMER_1_0_ROOT_MSVC_X86_64 is not set. Pass -GstRoot or set the env var."
}

$gstInspect = Join-Path $GstRoot "bin\gst-inspect-1.0.exe"
$gstLaunch = Join-Path $GstRoot "bin\gst-launch-1.0.exe"

if (-not (Test-Path $gstInspect)) { throw "Missing gst-inspect: $gstInspect" }
if (-not (Test-Path $gstLaunch)) { throw "Missing gst-launch: $gstLaunch" }
if (-not (Test-Path $PluginPath)) { throw "Missing plugin path: $PluginPath" }

$env:GST_PLUGIN_PATH = $PluginPath

function Invoke-GstLaunch {
  param([Parameter(Mandatory = $true)][string[]]$Args)

  & $gstLaunch @Args
  if ($LASTEXITCODE -ne 0) {
    throw "gst-launch failed with exit code $LASTEXITCODE"
  }
}

function Invoke-GstLaunchExpectFail {
  param([Parameter(Mandatory = $true)][string[]]$Args)

  $oldErrorActionPreference = $ErrorActionPreference
  $ErrorActionPreference = "Continue"
  try {
    & $gstLaunch @Args *> $null
  } finally {
    $ErrorActionPreference = $oldErrorActionPreference
  }
  if ($LASTEXITCODE -eq 0) {
    throw "gst-launch was expected to fail but succeeded"
  }
}

function Assert-FilesEqual {
  param(
    [Parameter(Mandatory = $true)][string]$Expected,
    [Parameter(Mandatory = $true)][string]$Actual,
    [Parameter(Mandatory = $true)][string]$Label
  )

  $expectedHash = (Get-FileHash -Algorithm SHA256 $Expected).Hash
  $actualHash = (Get-FileHash -Algorithm SHA256 $Actual).Hash

  if ($expectedHash -ne $actualHash) {
    throw "$Label mismatch: expected $expectedHash, got $actualHash"
  }
  Write-Host "[ok] $Label byte-for-byte match"
}

function Assert-Element {
  param([Parameter(Mandatory = $true)][string]$Name)

  & $gstInspect $Name *> $null
  if ($LASTEXITCODE -ne 0) {
    throw "Element '$Name' not found"
  }
  Write-Host "[ok] gst-inspect $Name"
}

function Wait-ProcessSafe {
  param(
    [Parameter(Mandatory = $true)]$Proc,
    [Parameter(Mandatory = $true)][int]$TimeoutSec
  )

  try {
    Wait-Process -Id $Proc.Id -Timeout $TimeoutSec
  } catch {
    if ($_.Exception.Message -notmatch "Cannot find a process") {
      throw
    }
  }
}

Write-Host "Using GST_PLUGIN_PATH=$env:GST_PLUGIN_PATH"

Assert-Element "alphapack"
Assert-Element "alphaunpack"

Write-Host "[run] alphapack -> alphaunpack local round-trip"
Invoke-GstLaunch -Args @(
  "-q",
  "videotestsrc", "num-buffers=60", "pattern=ball", "!",
  "video/x-raw,format=RGBA,width=640,height=360,framerate=30/1", "!",
  "alphapack", "!", "alphaunpack", "!", "fakesink"
)
Write-Host "[ok] local round-trip"

Write-Host "[run] alphapack RGB caps-selected round-trip"
Invoke-GstLaunch -Args @(
  "-q",
  "videotestsrc", "num-buffers=60", "pattern=ball", "!",
  "video/x-raw,format=BGRA,width=640,height=360,framerate=30/1", "!",
  "alphapack", "!", "video/x-raw,format=RGBA", "!",
  "alphaunpack", "!", "video/x-raw,format=RGBA", "!", "fakesink"
)
Write-Host "[ok] RGB caps-selected round-trip"

Write-Host "[run] alphapack -> alphaunpack YUV local round-trip"
Invoke-GstLaunch -Args @(
  "-q",
  "videotestsrc", "num-buffers=60", "pattern=ball", "!",
  "video/x-raw,format=AYUV,width=640,height=360,framerate=30/1", "!",
  "alphapack", "!", "alphaunpack", "!", "fakesink"
)
Write-Host "[ok] local YUV round-trip"

Write-Host "[run] alphapack YUV caps-selected round-trip"
Invoke-GstLaunch -Args @(
  "-q",
  "videotestsrc", "num-buffers=60", "pattern=ball", "!",
  "video/x-raw,format=VUYA,width=640,height=360,framerate=30/1", "!",
  "alphapack", "!", "video/x-raw,format=Y444", "!",
  "alphaunpack", "!", "video/x-raw,format=VUYA", "!", "fakesink"
)
Write-Host "[ok] YUV caps-selected round-trip"

$tmpDir = Join-Path ([System.IO.Path]::GetTempPath()) ("gst-alphapack-tests-" + [System.Guid]::NewGuid().ToString("N"))
New-Item -ItemType Directory -Path $tmpDir | Out-Null
try {
  $rgbaExpected = Join-Path $tmpDir "rgba-expected.raw"
  $rgbaActual = Join-Path $tmpDir "rgba-actual.raw"
  $ayuvExpected = Join-Path $tmpDir "ayuv-expected.raw"
  $ayuvActual = Join-Path $tmpDir "ayuv-actual.raw"
  $rgbaExpectedArg = $rgbaExpected.Replace("\", "/")
  $rgbaActualArg = $rgbaActual.Replace("\", "/")
  $ayuvExpectedArg = $ayuvExpected.Replace("\", "/")
  $ayuvActualArg = $ayuvActual.Replace("\", "/")

  Write-Host "[run] RGBA raw byte-for-byte round-trip"
  Invoke-GstLaunch -Args @(
    "-q",
    "videotestsrc", "num-buffers=5", "pattern=smpte", "!",
    "video/x-raw,format=RGBA,width=160,height=90,framerate=30/1", "!",
    "filesink", "location=$rgbaExpectedArg"
  )
  Invoke-GstLaunch -Args @(
    "-q",
    "videotestsrc", "num-buffers=5", "pattern=smpte", "!",
    "video/x-raw,format=RGBA,width=160,height=90,framerate=30/1", "!",
    "alphapack", "!", "video/x-raw,format=RGBA", "!",
    "alphaunpack", "!", "video/x-raw,format=RGBA", "!",
    "filesink", "location=$rgbaActualArg"
  )
  Assert-FilesEqual -Expected $rgbaExpected -Actual $rgbaActual -Label "RGBA round-trip"

  Write-Host "[run] AYUV raw byte-for-byte round-trip"
  Invoke-GstLaunch -Args @(
    "-q",
    "videotestsrc", "num-buffers=5", "pattern=smpte", "!",
    "video/x-raw,format=AYUV,width=160,height=90,framerate=30/1", "!",
    "filesink", "location=$ayuvExpectedArg"
  )
  Invoke-GstLaunch -Args @(
    "-q",
    "videotestsrc", "num-buffers=5", "pattern=smpte", "!",
    "video/x-raw,format=AYUV,width=160,height=90,framerate=30/1", "!",
    "alphapack", "!", "video/x-raw,format=Y444", "!",
    "alphaunpack", "!", "video/x-raw,format=AYUV", "!",
    "filesink", "location=$ayuvActualArg"
  )
  Assert-FilesEqual -Expected $ayuvExpected -Actual $ayuvActual -Label "AYUV round-trip"
} finally {
  Remove-Item -Recurse -Force $tmpDir -ErrorAction SilentlyContinue
}

Write-Host "[run] invalid caps rejection tests"
Invoke-GstLaunchExpectFail -Args @(
  "-q",
  "videotestsrc", "num-buffers=1", "!",
  "video/x-raw,format=RGB,width=160,height=181", "!",
  "alphaunpack", "!", "fakesink"
)
Invoke-GstLaunchExpectFail -Args @(
  "-q",
  "videotestsrc", "num-buffers=1", "!",
  "video/x-raw,format=AYUV,width=160,height=90", "!",
  "alphapack", "!", "video/x-raw,format=RGB", "!", "fakesink"
)
Write-Host "[ok] invalid caps rejected"

if ($RunSrt) {
  Write-Host "[run] SRT single-stream loopback (caller/listener)"

  $singleSenderArgs = @(
    "-q",
    "videotestsrc", "num-buffers=120", "is-live=true", "!",
    "video/x-raw,format=RGBA,width=640,height=360,framerate=30/1", "!",
    "alphapack", "!", "videoconvert", "!", "video/x-raw,format=I420", "!",
    "x264enc", "tune=zerolatency", "bitrate=2500", "key-int-max=30", "!",
    "h264parse", "!", "mpegtsmux", "!",
    "srtsink", "uri=srt://127.0.0.1:5000?mode=caller", "latency=120", "wait-for-connection=true", "auto-reconnect=false"
  )

  $singleReceiverArgs = @(
    "-q",
    "srtsrc", "uri=srt://:5000?mode=listener", "latency=120", "num-buffers=200", "auto-reconnect=false", "!",
    "tsdemux", "!", "h264parse", "!", "avdec_h264", "!",
    "videoconvert", "!", "video/x-raw,format=RGB", "!", "alphaunpack", "!", "fakesink"
  )

  $singleSender = $null
  $singleReceiver = $null
  try {
    $singleReceiver = Start-Process -FilePath $gstLaunch -ArgumentList $singleReceiverArgs -NoNewWindow -PassThru
    Start-Sleep -Milliseconds 700
    $singleSender = Start-Process -FilePath $gstLaunch -ArgumentList $singleSenderArgs -NoNewWindow -PassThru

    Wait-ProcessSafe -Proc $singleReceiver -TimeoutSec 90
    if (($null -ne $singleReceiver.ExitCode) -and ($singleReceiver.ExitCode -ne 0)) {
      throw "SRT single-stream receiver failed with exit code $($singleReceiver.ExitCode)"
    }
    Wait-ProcessSafe -Proc $singleSender -TimeoutSec 90
    if (($null -ne $singleSender.ExitCode) -and ($singleSender.ExitCode -ne 0)) {
      Write-Warning "SRT single-stream sender exit code: $($singleSender.ExitCode)"
    }
  } finally {
    if ($singleReceiver -and -not $singleReceiver.HasExited) {
      Stop-Process -Id $singleReceiver.Id -Force -ErrorAction SilentlyContinue
    }
    if ($singleSender -and -not $singleSender.HasExited) {
      Stop-Process -Id $singleSender.Id -Force -ErrorAction SilentlyContinue
    }
  }
  Write-Host "[ok] SRT single-stream loopback"

}

Write-Host "All smoke tests passed."
