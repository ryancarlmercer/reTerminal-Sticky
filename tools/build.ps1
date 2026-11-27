# Build (and optionally flash) the firmware with arduino-cli.
#   .\tools\build.ps1              compile only
#   .\tools\build.ps1 -Port COM5   compile and upload to the Sticky on COM5
#   .\tools\build.ps1 -List        show connected boards / ports
#
# Paths default to the setup this was developed on. Override them with
# parameters or environment variables:
#   -Cli     / $env:ARDUINO_CLI      path to arduino-cli.exe          (default: arduino-cli on PATH)
#   -Config  / $env:ARDUINO_CONFIG   arduino-cli config file           (default: arduino-cli's own)
#   -Library / $env:SEEED_GFX2_DIR   Seeed_GFX2 library folder to patch
#   -BuildDir                        build output folder               (default: .\build)
param(
  [string]$Port,
  [switch]$List,
  [string]$Cli = $(if ($env:ARDUINO_CLI) { $env:ARDUINO_CLI } else { "arduino-cli" }),
  [string]$Config = $env:ARDUINO_CONFIG,
  [string]$Library = $env:SEEED_GFX2_DIR,
  [string]$BuildDir
)

$fqbn   = "esp32:esp32:XIAO_ESP32S3:PSRAM=opi,PartitionScheme=default_8MB"
$root   = Split-Path $PSScriptRoot -Parent
$sketch = Join-Path $root "StickyOS"
if (-not $BuildDir) { $BuildDir = Join-Path $root "build" }
$cfgArgs = @()
if ($Config) { $cfgArgs = @("--config-file", $Config) }

if ($List) { & $Cli @cfgArgs board list; exit }

python -I (Join-Path $PSScriptRoot "build_stories.py")
if ($LASTEXITCODE -ne 0) { exit 1 }

if (-not $Library) {
  # Find Seeed_GFX2 in the Arduino user libraries folder
  $user = & $Cli @cfgArgs config get directories.user 2>$null | Where-Object { $_ -and $_.Trim() } | Select-Object -First 1
  if ($user) { $Library = Join-Path $user.Trim() "libraries\Seeed_GFX2" }
}
if ($Library -and (Test-Path $Library)) {
  python -I (Join-Path $PSScriptRoot "patch_seeed_gfx2.py") $Library
} else {
  Write-Warning "Seeed_GFX2 not found; pass -Library <folder> so it can be patched for ESP32 core 4.x"
}

& $Cli @cfgArgs compile -b $fqbn --build-path $BuildDir $sketch
if ($LASTEXITCODE -ne 0) { exit 1 }

if ($Port) {
  & $Cli @cfgArgs upload -b $fqbn -p $Port --input-dir $BuildDir $sketch
}
