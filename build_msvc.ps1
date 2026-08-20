# Build script: Set up MSVC2022 environment + Qt + qmake + nmake
$ErrorActionPreference = "Continue"

Write-Host "===== Setting up MSVC2022 build environment =====" -ForegroundColor Cyan

# Set Windows SDK location before entering VS Dev Shell
$env:WindowsSdkDir = "D:\Windows Kits\10"
$env:WindowsSDKVersion = "10.0.26100.0\"
$env:UCRTVersion = "10.0.26100.0"

# Import the DevShell module directly and enter VS dev environment
$devShellDll = "C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\Common7\Tools\Microsoft.VisualStudio.DevShell.dll"
Import-Module $devShellDll
Enter-VsDevShell -VsInstallPath "C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools" -DevCmdArguments "-arch=x64 -host_arch=x64" -SkipAutomaticLocation

# Verify INCLUDE has Windows SDK paths
Write-Host "===== Checking INCLUDE paths =====" -ForegroundColor Cyan
Write-Host $env:INCLUDE
Write-Host "---"

# If Windows SDK paths are missing, add them manually
if ($env:INCLUDE -notmatch "Windows Kits") {
    Write-Host "Windows SDK paths missing from INCLUDE, adding manually..." -ForegroundColor Yellow
    $sdkInc = "D:\Windows Kits\10\Include\10.0.26100.0"
    $env:INCLUDE = "$env:INCLUDE;$sdkInc\ucrt;$sdkInc\shared;$sdkInc\um;$sdkInc\winrt;$sdkInc\cppwinrt"
    Write-Host "Updated INCLUDE:"
    Write-Host $env:INCLUDE
}

# If LIB is missing Windows SDK paths, add them
if ($env:LIB -notmatch "Windows Kits") {
    Write-Host "Windows SDK paths missing from LIB, adding manually..." -ForegroundColor Yellow
    $sdkLib = "D:\Windows Kits\10\Lib\10.0.26100.0"
    $env:LIB = "$env:LIB;$sdkLib\ucrt\x64;$sdkLib\um\x64"
    Write-Host "Updated LIB:"
    Write-Host $env:LIB
}

# Add Windows SDK bin to PATH (for rc.exe and other tools)
$sdkBin = "D:\Windows Kits\10\bin\10.0.26100.0\x64"
if (Test-Path $sdkBin) {
    $env:PATH = "$sdkBin;" + $env:PATH
    Write-Host "Added Windows SDK bin to PATH: $sdkBin" -ForegroundColor Green
}

Write-Host "===== Setting Qt MSVC2022 path =====" -ForegroundColor Cyan
$env:PATH = "D:\Qt\6.10.3\msvc2022_64\bin;" + $env:PATH
$env:QTDIR = "D:\Qt\6.10.3\msvc2022_64"

Write-Host "===== Cleaning previous build artifacts =====" -ForegroundColor Cyan
Remove-Item -Recurse -Force "C:\Users\14004\Desktop\QT实训\untitled\release" -ErrorAction SilentlyContinue
Remove-Item -Recurse -Force "C:\Users\14004\Desktop\QT实训\untitled\debug" -ErrorAction SilentlyContinue
Remove-Item -Force "C:\Users\14004\Desktop\QT实训\untitled\Makefile" -ErrorAction SilentlyContinue
Remove-Item -Force "C:\Users\14004\Desktop\QT实训\untitled\Makefile.Release" -ErrorAction SilentlyContinue
Remove-Item -Force "C:\Users\14004\Desktop\QT实训\untitled\Makefile.Debug" -ErrorAction SilentlyContinue
Remove-Item -Force "C:\Users\14004\Desktop\QT实训\untitled\.qmake.stash" -ErrorAction SilentlyContinue

Write-Host "===== Running qmake =====" -ForegroundColor Cyan
Set-Location "C:\Users\14004\Desktop\QT实训\untitled"
$qmakeOutput = & qmake.exe untitled.pro -spec win32-msvc "CONFIG+=release" 2>&1
Write-Host $qmakeOutput
if ($LASTEXITCODE -ne 0) {
    Write-Host "ERROR: qmake failed with exit code $LASTEXITCODE" -ForegroundColor Red
    exit 1
}
Write-Host "qmake succeeded" -ForegroundColor Green

Write-Host "===== Running nmake =====" -ForegroundColor Cyan
$nmakeOutput = & nmake.exe release 2>&1
Write-Host $nmakeOutput
$buildExitCode = $LASTEXITCODE

if ($buildExitCode -ne 0) {
    Write-Host "ERROR: nmake failed with exit code $buildExitCode" -ForegroundColor Red
    exit 1
}

Write-Host "===== Build completed successfully =====" -ForegroundColor Green

# Verify the executable exists
$exePath = "C:\Users\14004\Desktop\QT实训\untitled\release\untitled.exe"
if (Test-Path $exePath) {
    Write-Host "Executable found: $exePath" -ForegroundColor Green
} else {
    Write-Host "WARNING: Executable not found at expected path" -ForegroundColor Yellow
}
