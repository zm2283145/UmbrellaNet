param(
    [ValidateSet('Debug', 'Release')]
    [string]$Configuration = 'Release'
)
$ErrorActionPreference = 'Stop'
$workspace = (Split-Path -Parent $PSScriptRoot) -replace '^\\\\\?\\', ''
Set-Location -LiteralPath $workspace
$build = Join-Path $workspace "build\$Configuration"
$localTmp = Join-Path $workspace "build\tmp"
New-Item -ItemType Directory -Force -Path $localTmp | Out-Null
$env:TEMP = $localTmp
$env:TMP = $localTmp

$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
$useMsvc = $false
if (Test-Path -LiteralPath $vswhere) {
    $installation = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    $hasWinSdk = @(Get-ChildItem "C:\Program Files (x86)\Windows Kits\10\Lib\*\um\x64\kernel32.lib", "D:\Windows Kits\10\Lib\*\um\x64\kernel32.lib" -ErrorAction SilentlyContinue).Count -gt 0
    if ($LASTEXITCODE -eq 0 -and $installation -and $hasWinSdk) {
        $useMsvc = $true
    }
}

if ($useMsvc) {
    $vcvars = Join-Path $installation 'VC\Auxiliary\Build\vcvars64.bat'
    $cmake = Join-Path $installation 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
    $ctest = Join-Path $installation 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\ctest.exe'
    $ninja = Join-Path $installation 'Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe'
    $installer = Split-Path -Parent $vswhere
    $command = "set `"PATH=$installer;%PATH%`" && call `"$vcvars`" >nul && `"$cmake`" -S `"$workspace`" -B `"$build`" -G Ninja `"-DCMAKE_MAKE_PROGRAM=$ninja`" -DCMAKE_BUILD_TYPE=$Configuration -DUMBRELLANET_BUILD_STANDALONE=ON -DUMBRELLANET_BUILD_TESTS=ON && `"$cmake`" --build `"$build`" && `"$ctest`" --test-dir `"$build`" --output-on-failure"
    & $env:ComSpec /d /c $command
    if ($LASTEXITCODE -ne 0) { throw "UmbrellaNet MSVC configure/build/tests failed with exit code $LASTEXITCODE" }
} elseif (Test-Path "C:\msys64\mingw64\bin\g++.exe") {
    $env:PATH = "C:\msys64\mingw64\bin;C:\msys64\usr\bin;$env:PATH"
    & "C:\msys64\mingw64\bin\cmake.exe" -S "$workspace" -B "$build" -G Ninja "-DCMAKE_BUILD_TYPE=$Configuration" "-DUMBRELLANET_BUILD_STANDALONE=ON" "-DUMBRELLANET_BUILD_TESTS=ON"
    if ($LASTEXITCODE -ne 0) { throw "UmbrellaNet MinGW CMake configure failed ($LASTEXITCODE)" }
    & "C:\msys64\mingw64\bin\cmake.exe" --build $build
    if ($LASTEXITCODE -ne 0) { throw "UmbrellaNet MinGW build failed ($LASTEXITCODE)" }
    & "C:\msys64\mingw64\bin\ctest.exe" --test-dir $build --output-on-failure
    if ($LASTEXITCODE -ne 0) { throw "UmbrellaNet CTest failed ($LASTEXITCODE)" }
} else {
    throw 'Neither MSVC + Windows 10/11 SDK nor C:\msys64\mingw64 C++20 toolchain was found.'
}
Write-Output "UmbrellaNet server executable: $build\umbrellanet_server.exe"
Write-Output "UmbrellaNet test suite:        $build\umbrellanet_tests.exe"
