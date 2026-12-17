<#
.SYNOPSIS
    Tests the Windows release of the OpenOMF HD remaster as a player gets it (docs/hd-remaster/18-phase12-results.md).

.DESCRIPTION
    Installer (-Installer):
      1. installs silently for the current user into <WorkDir>\installed (no shortcuts),
      2. checks that the game, its data, the shaders and the licenses are there,
      3. plays AIR-HIT.REC with the installed game, which finds its data itself (no OPENOMF_RESOURCE_PATH): the state
         trace and presentation events must equal the goldens,
      4. with -MesaDir and -Imgdiff: takes screenshots with the installed OpenGL3-HD renderer and its shaders, without
         and with the HD effects, which must equal the golden images,
      5. checks that playing wrote nothing into the installation folder,
      6. uninstalls silently and checks that the installation folder is gone.
    Portable ZIP (-Zip): unpacks it and does 2 to 5 with it.
    The game's settings and logs go to folders under WorkDir: the test never touches %APPDATA%\OpenOMF.
    cmake must be on the PATH. Exits with 1 on the first failure.
#>
param(
    [string]$Installer = "",
    [string]$Zip = "",
    [Parameter(Mandatory = $true)][string]$WorkDir,
    [string]$SourceDir = (Join-Path $PSScriptRoot "..\.."),
    [string]$MesaDir = "",
    [string]$Imgdiff = ""
)

$ErrorActionPreference = "Stop"
$SourceDir = [System.IO.Path]::GetFullPath($SourceDir)
$WorkDir = [System.IO.Path]::GetFullPath($WorkDir)
$scripts = Join-Path $SourceDir "cmake-scripts"
$rectests = Join-Path $SourceDir "rectests"

function Fail([string]$message) {
    Write-Host "FAILED: $message"
    exit 1
}

function Get-FileList([string]$dir) {
    Get-ChildItem -Path $dir -Recurse -File | ForEach-Object {
        "{0}|{1}|{2}" -f $_.FullName.Substring($dir.Length), $_.Length, $_.LastWriteTimeUtc.Ticks
    } | Sort-Object
}

function Test-Contents([string]$dir) {
    foreach ($file in @("openomf.exe", "resources\openomf.bk", "resources\gamecontrollerdb.txt", "resources\FIGHTR0.AF",
                        "resources\ARENA0.BK", "shaders\hd_post.frag", "shaders\hd_particle.frag", "shaders\hd_hud.frag",
                        "LICENSE",
                        "README-HD.txt")) {
        if (-not (Test-Path (Join-Path $dir $file))) {
            Fail "$file is missing in $dir"
        }
    }
    Write-Host "ok: game, data, shaders and licenses in $dir"
}

function Invoke-CMakeScript([string]$name, [string[]]$definitions) {
    $log = Join-Path $WorkDir "$name.log"
    $arguments = @($definitions) + @("-P", (Join-Path $scripts $(if ($name -like "shot*") { "RunScreenshotTest.cmake" } else { "RunRecTest.cmake" })))
    & cmake @arguments *> $log
    if ($LASTEXITCODE -ne 0) {
        Get-Content $log | Select-Object -Last 30 | Write-Host
        Fail "$name (see $log)"
    }
    Write-Host "ok: $name"
}

function Test-Rec([string]$name, [string]$exe) {
    # An empty RESOURCE_DIR: the game finds its resources next to its executable, as for a player.
    Invoke-CMakeScript $name @(
        "-DOPENOMF=$exe", "-DRESOURCE_DIR=", "-DREC=$rectests\AIR-HIT.REC", "-DDESCRIPTION=installed copy",
        "-DGOLDEN=$rectests\traces\AIR-HIT.trace", "-DPRESENTATION_GOLDEN=$rectests\presentation\AIR-HIT.events",
        "-DWORK_DIR=$WorkDir\$name", "-DEXPECT_FAIL=OFF")
}

function Test-Shots([string]$dir, [string]$kind) {
    $exe = Join-Path $dir "openomf.exe"
    $common = @("-DOPENOMF=$exe", "-DIMGDIFF=$Imgdiff", "-DRESOURCE_DIR=$dir", "-DREC=$rectests\AIR-HIT.REC",
                "-DTRACE_GOLDEN=$rectests\traces\AIR-HIT.trace", "-DMESA_DIR=$MesaDir", "-DRENDERER=OpenGL3-HD")
    Invoke-CMakeScript "shot-plus-$kind" ($common + @(
        "-DTICKS=100;199;299;386", "-DGOLDEN_DIR=$rectests\screenshots\AIR-HIT", "-DWORK_DIR=$WorkDir\shot-plus-$kind",
        "-DGAME_ARGS=--hd-pack=$WorkDir\shot-plus-$kind\no-pack"))
    Invoke-CMakeScript "shot-fx-$kind" ($common + @(
        "-DTICKS=126;149;372;378", "-DGOLDEN_DIR=$rectests\screenshots-fx\AIR-HIT", "-DWORK_DIR=$WorkDir\shot-fx-$kind",
        "-DGAME_ARGS=--hd-pack=$WorkDir\shot-fx-$kind\no-pack;--screenshot-alpha=0.5;--particles=on;--shake=smooth"))
}

if (Test-Path $WorkDir) {
    Remove-Item -Recurse -Force $WorkDir
}
New-Item -ItemType Directory -Force -Path $WorkDir | Out-Null

if ($Installer -ne "") {
    $installed = Join-Path $WorkDir "installed"
    $setup = Start-Process -FilePath $Installer -Wait -PassThru -ArgumentList @(
        "/VERYSILENT", "/SUPPRESSMSGBOXES", "/NORESTART", "/CURRENTUSER", "/NOICONS", "/TASKS=`"`"",
        "/DIR=`"$installed`"", "/LOG=`"$WorkDir\install.log`"")
    if ($setup.ExitCode -ne 0) {
        Fail "installer exit code $($setup.ExitCode) (see $WorkDir\install.log)"
    }
    Test-Contents $installed
    if (-not (Test-Path (Join-Path $installed "unins000.exe"))) {
        Fail "no uninstaller in $installed"
    }
    $before = Get-FileList $installed
    Test-Rec "rec-installed" (Join-Path $installed "openomf.exe")
    if ($MesaDir -ne "" -and $Imgdiff -ne "") {
        Test-Shots $installed "installed"
    }
    $after = Get-FileList $installed
    if (Compare-Object $before $after) {
        Fail "the game wrote into its installation folder: $(Compare-Object $before $after | Out-String)"
    }
    Write-Host "ok: nothing written into $installed"

    $uninstall = Start-Process -FilePath (Join-Path $installed "unins000.exe") -Wait -PassThru -ArgumentList @(
        "/VERYSILENT", "/SUPPRESSMSGBOXES", "/NORESTART", "/LOG=`"$WorkDir\uninstall.log`"")
    if ($uninstall.ExitCode -ne 0) {
        Fail "uninstaller exit code $($uninstall.ExitCode)"
    }
    # The uninstaller hands over to a copy of itself to delete its own file: wait for that.
    for ($i = 0; $i -lt 60 -and (Test-Path (Join-Path $installed "unins000.exe")); $i++) {
        Start-Sleep -Seconds 1
    }
    if ((Test-Path $installed) -and (Get-ChildItem -Path $installed -Recurse -File)) {
        Fail "files left after uninstalling: $(Get-ChildItem -Path $installed -Recurse -File | Out-String)"
    }
    Write-Host "ok: uninstalled, nothing left in $installed"
}

if ($Zip -ne "") {
    $unzipped = Join-Path $WorkDir "portable"
    Expand-Archive -Path $Zip -DestinationPath $unzipped
    $portable = Join-Path $unzipped "openomf"
    Test-Contents $portable
    $before = Get-FileList $portable
    Test-Rec "rec-portable" (Join-Path $portable "openomf.exe")
    if ($MesaDir -ne "" -and $Imgdiff -ne "") {
        Test-Shots $portable "portable"
    }
    if (Compare-Object $before (Get-FileList $portable)) {
        Fail "the game wrote into its own folder $portable"
    }
    Write-Host "ok: nothing written into $portable"
}

if ($Installer -eq "" -and $Zip -eq "") {
    Fail "nothing to test: give -Installer and/or -Zip"
}
Write-Host "All release tests passed"
