[CmdletBinding()]
param(
    [string]$BuildDirectory = "build",
    [string]$Configuration = "Release",
    [string]$Generator = "Visual Studio 17 2022",
    [string]$Architecture = "x64",
    [switch]$Launch
)

$ErrorActionPreference = "Stop"

# Mantiene los acentos y símbolos correctamente en PowerShell y en los procesos hijos.
$Utf8NoBom = [System.Text.UTF8Encoding]::new($false)
[Console]::InputEncoding = $Utf8NoBom
[Console]::OutputEncoding = $Utf8NoBom
$OutputEncoding = $Utf8NoBom
$root = Split-Path -Parent $PSScriptRoot
$buildPath = Join-Path $root $BuildDirectory

if (-not (Get-Command cmake -ErrorAction SilentlyContinue)) {
    throw "No se encontró CMake. Instala CMake 3.24 o posterior y asegúrate de que esté disponible en PATH."
}

Push-Location $root
try {
    Write-Host "==> Configurando AEVQOR Network Center"
    & cmake -S . -B $buildPath -G $Generator -A $Architecture -DBUILD_TESTING=ON
    if ($LASTEXITCODE -ne 0) { throw "Falló la configuración de CMake ($LASTEXITCODE)." }

    Write-Host "==> Compilando en configuración $Configuration"
    & cmake --build $buildPath --config $Configuration --parallel
    if ($LASTEXITCODE -ne 0) { throw "Falló la compilación ($LASTEXITCODE)." }

    Write-Host "==> Ejecutando pruebas automatizadas"
    & ctest --test-dir $buildPath -C $Configuration --output-on-failure --no-tests=error
    if ($LASTEXITCODE -ne 0) { throw "Fallaron las pruebas ($LASTEXITCODE)." }

    $desktopExecutable = Join-Path $buildPath "$Configuration\aevqor-network-center.exe"
    $consoleExecutable = Join-Path $buildPath "$Configuration\network-monitor.exe"
    foreach ($executable in @($desktopExecutable, $consoleExecutable)) {
        if (-not (Test-Path $executable)) {
            throw "La compilación terminó, pero no se encontró el ejecutable esperado: $executable"
        }
    }

    Write-Host ""
    Write-Host "La compilación y las pruebas finalizaron correctamente."
    Write-Host "Aplicación: $desktopExecutable"
    Write-Host "Consola: $consoleExecutable"

    if ($Launch) {
        Write-Host "==> Iniciando AEVQOR Network Center"
        Start-Process -FilePath $desktopExecutable
    } else {
        Write-Host "Inicia la aplicación de escritorio para revisar el panel."
    }
}
finally {
    Pop-Location
}
