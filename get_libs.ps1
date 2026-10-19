# Windows PowerShell version of get_libs.sh
$ErrorActionPreference = "Stop"
Set-Location $PSScriptRoot
New-Item -ItemType Directory -Force -Path src\third_party, assets | Out-Null

function Get($url, $dest) { Write-Host "-> $dest"; Invoke-WebRequest -Uri $url -OutFile $dest }

Get "https://raw.githubusercontent.com/lieff/minimp3/master/minimp3.h"    "src\third_party\minimp3.h"
Get "https://raw.githubusercontent.com/lieff/minimp3/master/minimp3_ex.h" "src\third_party\minimp3_ex.h"
Get "https://raw.githubusercontent.com/mackron/dr_libs/master/dr_flac.h"  "src\third_party\dr_flac.h"
Get "https://raw.githubusercontent.com/nothings/stb/master/stb_vorbis.c"  "src\third_party\stb_vorbis.c"

if (-not (Test-Path assets\font.ttf)) {
  $urls = @(
    "https://github.com/notofonts/notofonts.github.io/raw/main/fonts/NotoSans/hinted/ttf/NotoSans-Regular.ttf",
    "https://github.com/googlefonts/roboto/raw/main/src/hinted/Roboto-Regular.ttf",
    "https://github.com/dejavu-fonts/dejavu-fonts/raw/master/ttf/DejaVuSans.ttf")
  foreach ($u in $urls) {
    try { Invoke-WebRequest -Uri $u -OutFile assets\font.ttf; if ((Get-Item assets\font.ttf).Length -gt 0) { Write-Host "-> font ok"; break } } catch { Remove-Item assets\font.ttf -ErrorAction SilentlyContinue }
  }
}
Write-Host "done."
