[CmdletBinding()]
param(
    [string]$BuildDirectory = "build",
    [string]$Configuration = "Release",
    [string]$Generator = "Visual Studio 17 2022",
    [string]$Architecture = "x64"
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$buildPath = Join-Path $root $BuildDirectory

if (-not (Get-Command cmake -ErrorAction SilentlyContinue)) {
    throw "CMake was not found. Install CMake 3.24+ and ensure it is on PATH."
}

Push-Location $root
try {
    Write-Host "==> Configure AEVQOR Network Center"
    & cmake -S . -B $buildPath -G $Generator -A $Architecture -DBUILD_TESTING=ON
    if ($LASTEXITCODE -ne 0) { throw "CMake configuration failed ($LASTEXITCODE)." }

    Write-Host "==> Build $Configuration"
    & cmake --build $buildPath --config $Configuration --parallel
    if ($LASTEXITCODE -ne 0) { throw "Compilation failed ($LASTEXITCODE)." }

    Write-Host "==> Run automated tests"
    & ctest --test-dir $buildPath -C $Configuration --output-on-failure
    if ($LASTEXITCODE -ne 0) { throw "Tests failed ($LASTEXITCODE)." }

    $desktopExecutable = Join-Path $buildPath "$Configuration\aevqor-network-center.exe"
    $consoleExecutable = Join-Path $buildPath "$Configuration\network-monitor.exe"
    foreach ($executable in @($desktopExecutable, $consoleExecutable)) {
        if (-not (Test-Path $executable)) {
            throw "Build completed but expected executable was not found: $executable"
        }
    }

    Write-Host ""
    Write-Host "Build and tests completed successfully."
    Write-Host "Desktop: $desktopExecutable"
    Write-Host "Console: $consoleExecutable"
    Write-Host "Launch the desktop application to inspect the dashboard."
}
finally {
    Pop-Location
}
