# Builds bin\version.dll (StageTourDLSS) with MSVC x64.
# Usage: .\build.ps1 [-Install] [-Uninstall] [-Package] [-Probe] [-GameDir <folder of StageTour.exe>]
#   -Install    copies version.dll and nvngx_dlss.dll next to StageTour.exe (game closed).
#   -Package    makes bin\release\StageTourDLSS-<version>.zip (the two DLLs, README, licences).
#   -Uninstall  removes version.dll, nvngx_dlss.dll, the ini and the logs from the game folder.
#   -Probe      builds the investigation probe (tools\probe) instead of the mod.
# nvngx_dlss.dll (DLSS 310.9.16) comes from NVIDIA's Streamline 2.14.16 release (bin\x64), unzipped
# into third_party\streamline (shared with the other DLSS projects: falls back to E:\VisageDLSS's copy).
param(
    [switch]$Install,
    [switch]$Uninstall,
    [switch]$Package,
    [switch]$Probe,
    [string]$GameDir = "E:\SteamLibrary\steamapps\common\STAGE TOUR"
)
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$exe = "StageTour.exe"

function Assert-GameClosed {
    if (-not (Test-Path "$GameDir\$exe")) { throw "$exe not found in $GameDir (pass -GameDir)" }
    if (Get-Process ([IO.Path]::GetFileNameWithoutExtension($exe)) -ErrorAction SilentlyContinue) { throw "Close the game first." }
}

if ($Uninstall) {
    Assert-GameClosed
    foreach ($f in "version.dll", "nvngx_dlss.dll", "StageTourDLSS.ini", "StageTourDLSS.log", "StageTourProbe.log") {
        if (Test-Path "$GameDir\$f") { Remove-Item -Force "$GameDir\$f"; Write-Host "Removed $f" }
    }
    return
}

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
# vcvars64.bat runs vswhere by name and breaks on some PATH entries: minimal PATH (this process only).
$env:PATH = "$(Split-Path $vswhere);$env:SystemRoot\system32;$env:SystemRoot;$env:SystemRoot\System32\WindowsPowerShell\v1.0"
$vs = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vs) { throw "Visual Studio with the C++ x64 tools not found." }
$vcvars = Join-Path $vs "VC\Auxiliary\Build\vcvars64.bat"

$obj = "$root\bin\obj"
New-Item -ItemType Directory -Force $obj | Out-Null
$dll = "$root\bin\version.dll"
$mh = "$root\third_party\minhook\src"
$minhook = "`"$mh\buffer.c`" `"$mh\hook.c`" `"$mh\trampoline.c`" `"$mh\hde\hde64.c`""
if ($Probe) {
    $srcs = "`"$root\tools\probe\probe.cpp`" $minhook"
    $libs = "kernel32.lib user32.lib"
} else {
    $srcs = "`"$root\src\main.cpp`" `"$root\src\render.cpp`" `"$root\src\dlss11.cpp`" `"$root\src\overlay.cpp`" $minhook"
    $libs = "kernel32.lib user32.lib gdi32.lib advapi32.lib ole32.lib d3d11.lib `"$root\third_party\dlss\lib\nvsdk_ngx_s.lib`""
}

$cmd = @(
    "call `"$vcvars`" >nul",
    ("cl /nologo /std:c++17 /O2 /MT /W3 /GS /EHsc /D_CRT_SECURE_NO_WARNINGS /DNOMINMAX " +
     "/I`"$root\third_party\dlss\include`" /Fo`"$obj\\`" $srcs $libs " +
     "/link /DLL /MACHINE:X64 /DEF:`"$root\src\version.def`" /OUT:`"$dll`" " +
     "/IMPLIB:`"$obj\version.lib`" /PDB:`"$obj\version.pdb`" /DEBUG")
) -join " && "
cmd /c $cmd
if ($LASTEXITCODE) { throw "build failed" }
Write-Host "Built $dll"

$sl = "$root\third_party\streamline\bin\x64"
if (-not (Test-Path "$sl\nvngx_dlss.dll")) { $sl = "E:\VisageDLSS\third_party\streamline\bin\x64" }
if (($Install -or $Package) -and -not $Probe -and -not (Test-Path "$sl\nvngx_dlss.dll")) {
    throw "nvngx_dlss.dll not found (unzip NVIDIA's Streamline 2.14.16 into third_party\streamline)"
}

if ($Install) {
    Assert-GameClosed
    $old = "$GameDir\version.dll"
    if ((Test-Path $old) -and -not (Select-String -Path $old -Pattern "StageTourDLSS", "Stage Tour DLSS probe" -SimpleMatch -Quiet)) {
        throw "A different version.dll is already in $GameDir; not overwriting it."
    }
    Copy-Item $dll $GameDir -Force
    Write-Host "Installed version.dll"
    if (-not $Probe) {
        Copy-Item "$sl\nvngx_dlss.dll" $GameDir -Force
        Write-Host "Installed nvngx_dlss.dll"
        if (Test-Path "$GameDir\StageTourProbe.log") { Remove-Item -Force "$GameDir\StageTourProbe.log" }
    }
}

if ($Package -and -not $Probe) {
    $version = [regex]::Match((Get-Content "$root\src\version.h" -Raw), 'STD_VERSION "([^"]+)"').Groups[1].Value
    $name = "StageTourDLSS-$version"
    $stage = "$root\bin\release\$name"
    if (Test-Path $stage) { Remove-Item -Recurse -Force $stage }
    New-Item -ItemType Directory -Force "$stage\licenses" | Out-Null
    # version.dll and nvngx_dlss.dll go next to StageTour.exe.
    Copy-Item $dll, "$sl\nvngx_dlss.dll", "$root\README.md", "$root\LICENSE", "$root\THIRD_PARTY_NOTICES.txt" $stage
    Copy-Item "$sl\..\..\licenses\nvngx_dlss.license.txt" "$stage\licenses\NVIDIA-DLSS-LICENSE.txt"
    $zip = "$root\bin\release\$name.zip"
    if (Test-Path $zip) { Remove-Item -Force $zip }
    # Forward-slash entry names (Compress-Archive in PowerShell 5.1 writes backslashes, which
    # unzip tools on other systems mishandle).
    Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
    $archive = [IO.Compression.ZipFile]::Open($zip, [IO.Compression.ZipArchiveMode]::Create)
    try {
        Get-ChildItem $stage -Recurse -File | ForEach-Object {
            $entry = $_.FullName.Substring($stage.Length + 1).Replace('\', '/')
            [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($archive, $_.FullName, $entry,
                [IO.Compression.CompressionLevel]::Optimal)
        }
    } finally { $archive.Dispose() }
    Write-Host "Packaged $zip"
}
