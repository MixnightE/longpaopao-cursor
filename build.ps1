$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $MyInvocation.MyCommand.Path
$outDir = Join-Path $root 'build'
New-Item -ItemType Directory -Force -Path $outDir | Out-Null

$vcvars = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat'
if (-not (Test-Path $vcvars)) {
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    if (Test-Path $vswhere) {
        $vsPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
        if ($vsPath) { $vcvars = Join-Path $vsPath 'VC\Auxiliary\Build\vcvars64.bat' }
    }
}
if (-not (Test-Path $vcvars)) { throw "Visual Studio C++ Build Tools (vcvars64.bat) not found." }

$src = Join-Path $root 'src\main.cpp'
$exe = Join-Path $outDir 'ShuBeanCursor.exe'
$obj = Join-Path $outDir 'main.obj'
$libs = 'user32.lib gdi32.lib shell32.lib psapi.lib winmm.lib dwmapi.lib'

$cmd = "`"$vcvars`" >nul 2>&1 && cl /nologo /utf-8 /std:c++20 /O2 /Oi /Ot /fp:fast /arch:AVX2 /EHsc /W3 /I`"$root\src`" `"$src`" /Fo`"$obj`" /Fe`"$exe`" /link /SUBSYSTEM:CONSOLE $libs"
cmd.exe /c $cmd
if ($LASTEXITCODE -ne 0) { throw "MSVC build failed with exit code $LASTEXITCODE" }

$guiExe = Join-Path $outDir 'ShuBeanCursorDesktop.exe'
$guiCmd = "`"$vcvars`" >nul 2>&1 && cl /nologo /utf-8 /std:c++20 /O2 /Oi /Ot /fp:fast /arch:AVX2 /EHsc /W3 /I`"$root\src`" `"$src`" /Fo`"$obj`" /Fe`"$guiExe`" /link /SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup $libs"
cmd.exe /c $guiCmd
if ($LASTEXITCODE -ne 0) { throw "MSVC GUI build failed with exit code $LASTEXITCODE" }

Remove-Item -LiteralPath $obj -ErrorAction SilentlyContinue
Write-Host "Built:"
Write-Host "  $guiExe (Desktop app - double-click to run, no console window)"
Write-Host "  $exe (CLI/Preview/Benchmark tool)"
