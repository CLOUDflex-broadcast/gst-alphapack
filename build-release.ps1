param(
  [string]$Version = "1.2.0",
  [string]$GstRoot = $env:GSTREAMER_1_0_ROOT_MSVC_X86_64,
  [switch]$SkipTests
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

if ($Version -notmatch '^\d+\.\d+\.\d+(?:[-+][0-9A-Za-z.-]+)?$') {
  throw "Version must be a semantic version such as 1.2.0."
}
if (-not $GstRoot) {
  throw "Set GSTREAMER_1_0_ROOT_MSVC_X86_64 or pass -GstRoot."
}

$GstRoot = $GstRoot.TrimEnd("\", "/")
$env:GSTREAMER_1_0_ROOT_MSVC_X86_64 = $GstRoot

$sourceText = Get-Content -LiteralPath (Join-Path $PSScriptRoot "gstalphapack.c") -Raw
$embeddedVersion = [regex]::Match(
  $sourceText,
  'GST_PLUGIN_DEFINE\s*\([\s\S]*?plugin_init,\s*"(?<version>[^"]+)"'
).Groups["version"].Value
if ($embeddedVersion -ne $Version) {
  throw "Requested version $Version does not match plugin version $embeddedVersion."
}

$buildDir = Join-Path $PSScriptRoot "build\release-package"
$distDir = Join-Path $PSScriptRoot "dist"
$packageName = "gst-alphapack-v$Version-windows-x64"
$stageDir = Join-Path $buildDir $packageName
$zipPath = Join-Path $distDir "$packageName.zip"
$checksumPath = "$zipPath.sha256"

if (Test-Path -LiteralPath $buildDir) {
  $resolvedBuildDir = (Resolve-Path -LiteralPath $buildDir).Path
  $resolvedBuildRoot = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot "build")).Path
  if (-not $resolvedBuildDir.StartsWith("$resolvedBuildRoot\", [StringComparison]::OrdinalIgnoreCase)) {
    throw "Refusing to clean unexpected build directory: $resolvedBuildDir"
  }
  Remove-Item -LiteralPath $resolvedBuildDir -Recurse -Force
}

New-Item -ItemType Directory -Path $stageDir -Force | Out-Null
New-Item -ItemType Directory -Path $distDir -Force | Out-Null

& cmake -S $PSScriptRoot -B $buildDir -G "Visual Studio 17 2022" -A x64
if ($LASTEXITCODE -ne 0) { throw "CMake configuration failed." }

& cmake --build $buildDir --config Release --clean-first
if ($LASTEXITCODE -ne 0) { throw "Release build failed." }

$pluginDll = Join-Path $buildDir "Release\gstalphapack.dll"
if (-not (Test-Path -LiteralPath $pluginDll)) {
  throw "Expected build output was not found: $pluginDll"
}

if (-not $SkipTests) {
  & (Join-Path $PSScriptRoot "smoke-test.ps1") `
    -GstRoot $GstRoot `
    -PluginPath (Split-Path -Parent $pluginDll)
}

Copy-Item -LiteralPath $pluginDll -Destination $stageDir
Copy-Item -LiteralPath (Join-Path $PSScriptRoot "release\install.ps1") -Destination $stageDir
Copy-Item -LiteralPath (Join-Path $PSScriptRoot "release\README-WINDOWS.md") -Destination $stageDir

if (Test-Path -LiteralPath $zipPath) {
  Remove-Item -LiteralPath $zipPath -Force
}
if (Test-Path -LiteralPath $checksumPath) {
  Remove-Item -LiteralPath $checksumPath -Force
}

Compress-Archive -LiteralPath $stageDir -DestinationPath $zipPath -CompressionLevel Optimal
$hash = (Get-FileHash -LiteralPath $zipPath -Algorithm SHA256).Hash.ToLowerInvariant()
"$hash  $packageName.zip" | Set-Content -LiteralPath $checksumPath -Encoding ascii
$releaseNotesPath = Join-Path $PSScriptRoot "release\RELEASE_NOTES_v$Version.md"
if (Test-Path -LiteralPath $releaseNotesPath) {
  Copy-Item -LiteralPath $releaseNotesPath -Destination $distDir -Force
} else {
  Write-Warning "No release notes found at $releaseNotesPath; continuing without them."
}

Write-Host ""
Write-Host "Release package created:"
Write-Host "  $zipPath"
Write-Host "  $checksumPath"
Write-Host "SHA256: $hash"
