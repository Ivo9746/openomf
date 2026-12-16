<#
.SYNOPSIS
    Builds the Windows release of the OpenOMF HD remaster: a portable ZIP and an installer
    (docs/hd-remaster/18-phase12-results.md).

.DESCRIPTION
    Takes a CMake build folder in which the Release configuration of openomf has been built, and:
      1. installs it (cmake --install) into <OutputDir>\stage\openomf,
      2. adds the original game data from openomf-assets.zip (the OMF 2097 freeware files) and, if given, the mods,
      3. adds README-HD.txt,
      4. writes <OutputDir>\openomf-hd-<edition>-windows-x64.zip (an "openomf" folder, like the OpenOMF releases),
      5. compiles openomf-hd.iss with Inno Setup into <OutputDir>\openomf-hd-<edition>-windows-x64-setup.exe.
    cmake must be on the PATH. Inno Setup 6 is found on the PATH or in its usual folders, or given with -Iscc.

.EXAMPLE
    .\build-release.ps1 -BuildDir ..\..\build -AssetsZip openomf-assets.zip -OutputDir out -HdEdition hd.1
#>
param(
    [Parameter(Mandatory = $true)][string]$BuildDir,
    [Parameter(Mandatory = $true)][string]$AssetsZip,
    [Parameter(Mandatory = $true)][string]$OutputDir,
    [string]$ModsZip = "",
    [string]$HdEdition = "dev",
    [string]$Iscc = "",
    [switch]$NoInstaller
)

$ErrorActionPreference = "Stop"

function Find-Iscc {
    if ($Iscc -ne "") {
        return $Iscc
    }
    $command = Get-Command "ISCC.exe" -ErrorAction SilentlyContinue
    if ($null -ne $command) {
        return $command.Source
    }
    $candidates = @(
        (Join-Path ${env:ProgramFiles(x86)} "Inno Setup 6\ISCC.exe"),
        (Join-Path $env:ProgramFiles "Inno Setup 6\ISCC.exe"),
        (Join-Path $env:LOCALAPPDATA "Programs\Inno Setup 6\ISCC.exe")
    )
    foreach ($candidate in $candidates) {
        if (Test-Path $candidate) {
            return $candidate
        }
    }
    throw "Inno Setup 6 (ISCC.exe) not found: install it, or pass -Iscc, or use -NoInstaller for the ZIP only"
}

$OutputDir = [System.IO.Path]::GetFullPath($OutputDir)
New-Item -ItemType Directory -Force -Path $OutputDir | Out-Null
$stageRoot = Join-Path $OutputDir "stage"
if (Test-Path $stageRoot) {
    Remove-Item -Recurse -Force $stageRoot
}

# 1. The game as CMake installs it: openomf.exe, resources\openomf.bk, gamecontrollerdb.txt, shaders, licenses
& cmake --install $BuildDir --config Release --prefix $stageRoot
if ($LASTEXITCODE -ne 0) {
    throw "cmake --install failed"
}
$stage = Join-Path $stageRoot "openomf"
$exe = Join-Path $stage "openomf.exe"
if (-not (Test-Path $exe)) {
    throw "$exe was not installed: is the Release configuration built in $BuildDir?"
}

# 2. The original game data, and the mods if given
$unpack = Join-Path $OutputDir "unpack"
if (Test-Path $unpack) {
    Remove-Item -Recurse -Force $unpack
}
Expand-Archive -Path $AssetsZip -DestinationPath $unpack
$gameData = Join-Path $unpack "OMF2097"
if (-not (Test-Path (Join-Path $gameData "FIGHTR0.AF"))) {
    throw "$AssetsZip has no OMF2097\FIGHTR0.AF"
}
Copy-Item -Path (Join-Path $gameData "*") -Destination (Join-Path $stage "resources") -Recurse -Force
Remove-Item -Recurse -Force $unpack
if ($ModsZip -ne "") {
    $mods = Join-Path $stage "mods"
    New-Item -ItemType Directory -Force -Path $mods | Out-Null
    Expand-Archive -Path $ModsZip -DestinationPath $mods -Force
}

# 3. Read me
Copy-Item -Path (Join-Path $PSScriptRoot "README-HD.txt") -Destination $stage

# The version comes from the executable, so the installer always says what it installs.
$info = (Get-Item $exe).VersionInfo
$version = "{0}.{1}.{2}" -f $info.FileMajorPart, $info.FileMinorPart, $info.FileBuildPart
$versionText = $info.ProductVersion
if (-not $versionText.EndsWith(" HD $HdEdition")) {
    throw "openomf.exe is HD build '$versionText', not '$HdEdition': configure the build with -DOMF_HD_EDITION=$HdEdition"
}

# 4. Portable ZIP
$zip = Join-Path $OutputDir "openomf-hd-$HdEdition-windows-x64.zip"
if (Test-Path $zip) {
    Remove-Item -Force $zip
}
Compress-Archive -Path $stage -DestinationPath $zip
Write-Host "Portable ZIP: $zip"

# 5. Installer
if (-not $NoInstaller) {
    $isccExe = Find-Iscc
    & $isccExe /Q "/DStageDir=$stage" "/DOutputDir=$OutputDir" "/DAppVersion=$version" `
        "/DAppVersionText=$versionText" "/DHdEdition=$HdEdition" (Join-Path $PSScriptRoot "openomf-hd.iss")
    if ($LASTEXITCODE -ne 0) {
        throw "Inno Setup failed"
    }
    Write-Host ("Installer: " + (Join-Path $OutputDir "openomf-hd-$HdEdition-windows-x64-setup.exe"))
}
Write-Host "OpenOMF $versionText"
