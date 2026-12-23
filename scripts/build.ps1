<#
.SYNOPSIS
  Builds Luna with only the Visual Studio C++ tools (no CMake needed).
.EXAMPLE
  scripts\build.ps1                    # dist\Luna-<version>.exe
  scripts\build.ps1 -Config Dev        # build\Dev\Luna.exe, with a diagnostics log
  scripts\build.ps1 -Tests             # also builds the test and benchmark tools
  scripts\build.ps1 -Icons             # first redraws resources\icons from resources\logo.png
#>
param([ValidateSet('Release', 'Dev')][string]$Config = 'Release', [switch]$Tests, [switch]$Icons)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot
$out = Join-Path $root "build\$Config"
$obj = Join-Path $out 'obj'
New-Item -ItemType Directory -Force $obj | Out-Null

if (-not $env:VCToolsInstallDir) {
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    $vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (-not $vs) { throw 'Visual Studio with the C++ x64 tools was not found.' }
    $env:Path = "$(Split-Path $vswhere);$env:Path"
    cmd /c "`"$vs\VC\Auxiliary\Build\vcvars64.bat`" >nul && set" | ForEach-Object {
        if ($_ -match '^([^=]+)=(.*)$') { Set-Item "env:$($Matches[1])" $Matches[2] }
    }
}
function Invoke-Tool([string]$tool, [string[]]$arguments) {
    & $tool @arguments
    if ($LASTEXITCODE) { throw "$tool failed with exit code $LASTEXITCODE" }
}

Push-Location $root
try {
    foreach ($s in 'VS', 'PS') {
        Invoke-Tool fxc @('/nologo', '/O3', '/Qstrip_reflect', '/Qstrip_debug', '/T', "$($s.ToLower())_4_0", '/E', "${s}Main",
            '/Vn', "kScale$s", '/Fh', "$obj\Scale$s.h", 'src\capture\Scale.hlsl') | Out-Null
    }

    $common = '/nologo', '/MP', '/std:c++20', '/permissive-', '/utf-8', '/W4', '/sdl', '/GR-', '/Gy', '/Gw', '/Zi', '/FS', '/guard:cf',
        '/DUNICODE', '/D_UNICODE', '/DNOMINMAX', '/DWIN32_LEAN_AND_MEAN', '/D_WIN32_WINNT=0x0A00', '/Isrc', "/I$obj", '/MT'
    $app = if ($Config -eq 'Release') { '/O1', '/GL', '/D_HAS_EXCEPTIONS=0' } else { '/O2', '/D_HAS_EXCEPTIONS=0', '/DLUNA_DIAGNOSTICS' }
    $libs = 'mfplat.lib', 'mf.lib', 'mfuuid.lib', 'wmcodecdspuuid.lib', 'd3d11.lib', 'dxgi.lib', 'dxguid.lib', 'ole32.lib',
        'user32.lib', 'gdi32.lib', 'shell32.lib', 'shlwapi.lib', 'advapi32.lib', 'comctl32.lib', 'gdiplus.lib', 'delayimp.lib', 'winhttp.lib', 'bcrypt.lib', 'version.lib'
    # Loaded on first use, which keeps the idle process small.
    $delay = 'mfplat', 'mf', 'd3d11', 'dxgi', 'comctl32', 'gdiplus', 'winhttp', 'bcrypt', 'version' | ForEach-Object { "/DELAYLOAD:$_.dll" }
    $link = '/link', '/INCREMENTAL:NO', '/OPT:REF', '/OPT:ICF', '/guard:cf', '/CETCOMPAT', '/DYNAMICBASE', '/HIGHENTROPYVA', '/NXCOMPAT',
        '/DEPENDENTLOADFLAG:0x800', '/DEBUG:FULL', '/PDBALTPATH:%_PDB%', '/MANIFEST:NO'
    if ($Config -eq 'Release') { $link += '/LTCG' }

    if ($Icons) {
        $o = New-Item -ItemType Directory -Force "$out\iconobj"
        Invoke-Tool cl ($common + '/O2' + 'tools\MakeIcons.cpp' + 'src\ui\Graphics.cpp' + 'src\ui\Moon.cpp' + "/Fo$o\" + "/Fd$o\t.pdb" +
            "/Fe$out\MakeIcons.exe" + '/link' + '/INCREMENTAL:NO' + 'gdiplus.lib' + 'gdi32.lib' + 'user32.lib' + 'shlwapi.lib' + 'ole32.lib')
        Invoke-Tool "$out\MakeIcons.exe" @('resources\icons', 'resources\logo.png')
    }
    Invoke-Tool rc @('/nologo', '/fo', "$obj\Luna.res", 'resources\Luna.rc')

    $sources = (Get-ChildItem src -Recurse -Filter *.cpp).FullName
    Invoke-Tool cl ($common + $app + $sources + "/Fo$obj\" + "/Fd$obj\Luna.pdb" + "/Fe$out\Luna.exe" + $link + $delay + "$obj\Luna.res" + $libs + '/SUBSYSTEM:WINDOWS')

    if ($Tests) {
        $testObj = New-Item -ItemType Directory -Force "$out\testobj"
        $engine = 'src\encoding\Encoders.cpp', 'src\encoding\RecordingWriter.cpp', 'src\platform\Common.cpp', 'src\audio\AudioSource.cpp', 'src\capture\Displays.cpp', 'src\recording\RecordingFile.cpp'
        foreach ($t in Get-ChildItem tests -Filter *.cpp) {
            $o = New-Item -ItemType Directory -Force "$testObj\$($t.BaseName)"
            Invoke-Tool cl ($common + '/O2' + '/EHsc' + '/fp:fast' + '/D_CRT_SECURE_NO_WARNINGS' + '/wd4100' + '/wd4244' + $t.FullName + $engine + "/Fo$o\" +
                "/Fd$o\t.pdb" + "/Fe$out\$($t.BaseName).exe" + '/link' + '/INCREMENTAL:NO' + $libs + 'winmm.lib' + 'mfreadwrite.lib')
        }
    }
    if ($Config -eq 'Release') {
        New-Item -ItemType Directory -Force dist | Out-Null
        $version = (Select-String resources\resource.h -Pattern 'LUNA_VERSION "(.+)"').Matches[0].Groups[1].Value
        Copy-Item "$out\Luna.exe" "dist\Luna-$version.exe" -Force
        Get-Item "dist\Luna-$version.exe" | Select-Object Name, Length
    }
}
finally { Pop-Location }
