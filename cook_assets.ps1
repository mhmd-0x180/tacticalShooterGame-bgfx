<#
.SYNOPSIS
    Automated Asset Pipeline & Cooker for TacticalShooterGame.
    Bakes maps, models, shaders, and packages the runtime base.pak archive.
#>

param (
    [switch]$BuildTools,
    [switch]$BakeAllMaps,
    [switch]$BakeAllModels,
    [string]$MapGlb,
    [string]$ModelGlb
)

$ErrorActionPreference = "Stop"
$WorkspaceRoot = $PSScriptRoot
Set-Location $WorkspaceRoot

$BuildBinDir = Join-Path $WorkspaceRoot "build\bin"
$PakTool = Join-Path $BuildBinDir "PakTool.exe"
$MapBaker = Join-Path $BuildBinDir "MapBaker.exe"
$ModelBaker = Join-Path $BuildBinDir "ModelBaker.exe"
$AssetsDir = Join-Path $WorkspaceRoot "assets"
$OutputPak = Join-Path $BuildBinDir "paks\base.pak"

Write-Host "========================================================" -ForegroundColor Cyan
Write-Host "     TacticalShooterGame Asset Pipeline & Cooker        " -ForegroundColor Cyan
Write-Host "========================================================" -ForegroundColor Cyan

# 1. Build Tools & Shaders if requested or if binaries are missing
if ($BuildTools -or !(Test-Path $PakTool) -or !(Test-Path $MapBaker) -or !(Test-Path $ModelBaker)) {
    Write-Host "[1/4] Building Baking Tools & Shader Compiler..." -ForegroundColor Yellow
    cmake --build build --target PakTool MapBaker ModelBaker compile_bgfx_shaders
    if ($LASTEXITCODE -ne 0) {
        Write-Error "Failed to build tools."
        exit $LASTEXITCODE
    }
} else {
    Write-Host "[1/4] Updating Shaders..." -ForegroundColor Yellow
    cmake --build build --target compile_bgfx_shaders
}

# 2. Automatically Bake All Maps found in assets/maps/ (or specific map)
$mapFiles = if ($MapGlb) { @(Get-Item $MapGlb) } else { Get-ChildItem -Path (Join-Path $AssetsDir "maps") -Filter "*.glb" -ErrorAction SilentlyContinue }
if ($mapFiles -and $mapFiles.Count -gt 0) {
    foreach ($m in $mapFiles) {
        $mapName = $m.BaseName
        $outMapBin = Join-Path $AssetsDir "baked\maps\$mapName.bin"
        $needsBake = !(Test-Path $outMapBin) -or ($m.LastWriteTime -gt (Get-Item $outMapBin).LastWriteTime)
        if ($needsBake -or $MapGlb) {
            Write-Host "[2/4] Baking Map: $($m.FullName) -> $outMapBin" -ForegroundColor Magenta
            & $MapBaker $m.FullName $outMapBin
        } else {
            Write-Host "[2/4] Map up-to-date: $mapName.bin" -ForegroundColor DarkGray
        }
    }
} else {
    Write-Host "[2/4] No maps found to bake." -ForegroundColor DarkGray
}

# 3. Automatically Bake All Models found in assets/models/ (or specific model)
if ($ModelGlb) {
    if (Test-Path $ModelGlb) {
        Write-Host "[3/4] Baking Model: $ModelGlb" -ForegroundColor Magenta
        & $ModelBaker $ModelGlb
    } else {
        Write-Warning "Model file not found: $ModelGlb"
    }
} else {
    $modelsDir = Join-Path $AssetsDir "models"
    if (Test-Path $modelsDir) {
        Write-Host "[3/4] Baking Models in $modelsDir..." -ForegroundColor Magenta
        & $ModelBaker $modelsDir
    }
}

# 4. Sync Authored Static Assets (audio, fonts, ui) into assets/baked/
Write-Host "[4/5] Syncing Static Assets (audio, fonts, ui) -> assets/baked/..." -ForegroundColor Yellow
$staticFolders = @("audio", "fonts", "ui")
foreach ($folder in $staticFolders) {
    $src = Join-Path $AssetsDir $folder
    $dst = Join-Path $AssetsDir "baked\$folder"
    if (Test-Path $src) {
        if (!(Test-Path $dst)) { New-Item -ItemType Directory -Path $dst -Force | Out-Null }
        Copy-Item -Path "$src\*" -Destination $dst -Recurse -Force
    }
}

# 5. Pack final base.pak ONLY from assets/baked/
$BakedDir = Join-Path $AssetsDir "baked"
Write-Host "[5/5] Packing Runtime Archive from '$BakedDir' -> $OutputPak" -ForegroundColor Green
& $PakTool $BakedDir $OutputPak

Write-Host "`n[Success] Game assets packaged successfully from $BakedDir!" -ForegroundColor Green
Write-Host "Run 'build\bin\client.exe' to play." -ForegroundColor Cyan
