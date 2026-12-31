# Installs rudo for the current user, without administrator rights. Keep this file ASCII: PowerShell 5 garbles anything else.
#   ./install.ps1               from the unpacked package
#   ./install.ps1 -Uninstall    removes it
# $env:RUDO_BIN changes the folder; $env:RUDO_NO_PATH = "1" leaves the PATH alone.
param([switch]$Uninstall)
$ErrorActionPreference = "Stop"
$bin = $env:RUDO_BIN
if (-not $bin) { $bin = Join-Path $env:LOCALAPPDATA "Programs\rudo" }

# The PATH of the user, without expanding the variables inside it (%USERPROFILE%...).
function Update-UserPath([scriptblock]$change) {
    if ($env:RUDO_NO_PATH) { return }
    $key = [Microsoft.Win32.Registry]::CurrentUser.CreateSubKey("Environment")
    try {
        $before = [string]$key.GetValue("Path", "", [Microsoft.Win32.RegistryValueOptions]::DoNotExpandEnvironmentNames)
        $after = (& $change @($before -split ";" | Where-Object { $_ })) -join ";"
        if ($after -ne $before) {
            $key.SetValue("Path", $after, [Microsoft.Win32.RegistryValueKind]::ExpandString)
            [Environment]::SetEnvironmentVariable("RUDO_NOTIFY", $null, "User")  # tells Windows about the change
        }
    } finally {
        $key.Close()
    }
}

function Install-Binary([string]$exe) {
    New-Item -ItemType Directory -Force $bin | Out-Null
    $target = Join-Path $bin "rudo.exe"
    try { Copy-Item $exe $target -Force }
    catch { throw "Cannot write $target. If rudo is running, close it and try again. ($_)" }
    $version = & $target --version
    if ($LASTEXITCODE -ne 0) { throw "The installed program does not start" }
    Update-UserPath { param($dirs) @($dirs | Where-Object { $_ -ne $bin }) + $bin }
    Write-Host "$version installed in $bin"
    Write-Host "Open a new terminal and check it with: rudo doctor"
}

if ($Uninstall) {
    $target = Join-Path $bin "rudo.exe"
    if (Test-Path $target) { Remove-Item $target -Force }
    Update-UserPath { param($dirs) @($dirs | Where-Object { $_ -ne $bin }) }
    Write-Host "rudo removed from $bin"
    return
}

$packaged = Join-Path $PSScriptRoot "bin/rudo.exe"
if (-not (Test-Path $packaged)) { throw "Run this script from the unpacked package" }
Install-Binary $packaged
