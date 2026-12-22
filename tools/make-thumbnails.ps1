# Renders the preset pictures of the F8 menu (thumbnails/*.jpg, embedded in the DLL) from a
# frame capture, with the previewer. Run it again after changing a preset's look.
#
#   powershell -File tools/make-thumbnails.ps1 -Capture <capture.tmcap> [-Preview build/Release/tmvs_preview.exe]
#
# The pictures in the repo come from a capture at the Stadium start gate (A04-Acrobatic, day, car,
# sky and the sun behind the arch in view; capture_109, 2026-10-17): every preset shows its sky,
# light and weather there, the night presets their night sky over the day map.
# Horror is the exception: its picture comes from a night map (C12-Obstacle at the start, capture_467,
# Extreme, previewer with --carpose 0), over a day map its fog leaves nothing to see. Put it back after a run
# with a day capture.
param(
    [Parameter(Mandatory = $true)][string]$Capture,
    [string]$Preview = ''
)
$ErrorActionPreference = 'Stop'
# Windows PowerShell 5.1 has no $PSScriptRoot in parameter defaults.
if (-not $Preview) { $Preview = "$PSScriptRoot\..\build\Release\tmvs_preview.exe" }
$Preview = (Resolve-Path $Preview).Path
$capturePath = (Resolve-Path $Capture).Path
# The batch file splits a job at spaces, and the repo often sits in a folder with one
# ("tm shaders"): the pictures are named relative to the repo instead.
Push-Location "$PSScriptRoot\.."
$out = 'thumbnails'

# Same order as the Preset enum (src/config.h) and the ids in thumbnails.rc.
$presets = @('Vibrant', 'Realistic', 'Golden Hour', 'Dreamy', 'Neon', 'Horizon', 'Aurora', 'Competition',
             'Performance', 'Rainy', 'Replay Cinema', 'Storm', 'Snowstorm', 'Horror', 'Night')
$jobs = Join-Path $env:TEMP 'tmvs_thumbnails.txt'
$lines = foreach ($p in $presets) {
    $file = ($p.ToLower() -replace ' ', '_') + '.jpg'
    # Preset names with spaces are written with underscores in batch files.
    # Horror gets its look from the level (config.cpp applyHorrorLevel), the preset alone is only its base.
    $level = if ($p -eq 'Horror') { ' intensity=3' } else { '' }
    "$out\$file cap=$capturePath preset=$($p -replace ' ', '_')$level"
}
Set-Content -Path $jobs -Value $lines -Encoding ascii
try {
    & $Preview $capturePath "$out\unused.bmp" --batch $jobs
} finally {
    Pop-Location
    Remove-Item $jobs
}
