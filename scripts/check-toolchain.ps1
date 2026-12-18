# Checks what this Windows machine needs to build and test the plugin.
# Run from the project folder:  powershell -ExecutionPolicy Bypass -File scripts\check-toolchain.ps1
# Works in Windows PowerShell 5.1 and PowerShell 7. Read-only: changes nothing.

$ErrorActionPreference = 'Continue'
$results = @()
function Report($name, $ok, $detail) {
    $script:results += [pscustomobject]@{ Check = $name; Status = $(if ($ok) { 'OK' } else { 'MISSING' }); Detail = $detail }
}

# Visual Studio 2022 or 2026 with the C++ desktop workload
$vsLabel = 'Visual Studio 2022/2026 (C++ tools)'
$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
if (Test-Path $vswhere) {
    $vs = & $vswhere -version '[17.0,19.0)' -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -format json | ConvertFrom-Json
    if ($vs) { Report $vsLabel $true "$($vs[0].displayName) $($vs[0].installationVersion)" }
    else {
        $any = & $vswhere -all -products * -format json | ConvertFrom-Json
        $names = ($any | ForEach-Object { "$($_.displayName) $($_.installationVersion)" }) -join '; '
        Report $vsLabel $false $(if ($names) { "Found without C++ x64 tools: $names" } else { 'No Visual Studio found' })
    }
} else { Report $vsLabel $false 'vswhere.exe not found (Visual Studio Installer missing)' }

# Windows 10/11 SDK 10.0.22621 (preset pins it)
$sdkRoot = 'C:\Program Files (x86)\Windows Kits\10\Include'
$sdks = @(); if (Test-Path $sdkRoot) { $sdks = Get-ChildItem $sdkRoot -Directory | Select-Object -ExpandProperty Name }
Report 'Windows SDK 10.0.22621' ($sdks -contains '10.0.22621.0') $(if ($sdks) { "Installed: $($sdks -join ', ')" } else { 'No Windows SDK found' })

# CMake 3.28+
$cmakeExe = (Get-Command cmake -ErrorAction SilentlyContinue).Source
if (-not $cmakeExe -and (Test-Path $vswhere)) {
    # Fall back to the CMake bundled with Visual Studio (on PATH only in a Developer PowerShell)
    $vsPath = & $vswhere -latest -products * -property installationPath
    $bundled = if ($vsPath) { Join-Path $vsPath 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe' }
    if ($bundled -and (Test-Path $bundled)) { $cmakeExe = $bundled }
}
if ($cmakeExe) {
    $v = ((& $cmakeExe --version) | Select-Object -First 1) -replace 'cmake version ', ''
    Report 'CMake 3.28+' ([version]($v -replace '-.*$', '') -ge [version]'3.28') "cmake $v at $cmakeExe"
} else { Report 'CMake 3.28+' $false 'cmake not on PATH and no Visual Studio bundled CMake found' }

# Git
$git = Get-Command git -ErrorAction SilentlyContinue
Report 'Git' ([bool]$git) $(if ($git) { (& git --version) } else { 'git not on PATH' })

# PowerShell 7 (only for the CI-style build scripts)
$pwsh = Get-Command pwsh -ErrorAction SilentlyContinue
Report 'PowerShell 7 (optional)' ([bool]$pwsh) $(if ($pwsh) { (& pwsh -NoProfile -Command '$PSVersionTable.PSVersion.ToString()') } else { 'Not installed; only needed for .github scripts' })

# OBS Studio install (to test the plugin)
$obsExe = @("$env:ProgramFiles\obs-studio\bin\64bit\obs64.exe", "${env:ProgramFiles(x86)}\obs-studio\bin\64bit\obs64.exe") | Where-Object { Test-Path $_ } | Select-Object -First 1
if ($obsExe) {
    $ver = (Get-Item $obsExe).VersionInfo.ProductVersion
    Report 'OBS Studio 30+' ([version](($ver -split '[^0-9.]')[0]) -ge [version]'30.0') "OBS $ver at $obsExe"
} else { Report 'OBS Studio 30+' $false 'obs64.exe not found in Program Files' }

# Microsoft Office COM servers
foreach ($app in 'PowerPoint', 'Word', 'Excel') {
    $clsid = (Get-ItemProperty "Registry::HKEY_CLASSES_ROOT\$app.Application\CLSID" -ErrorAction SilentlyContinue).'(default)'
    $ver = (Get-ItemProperty "Registry::HKEY_CLASSES_ROOT\$app.Application\CurVer" -ErrorAction SilentlyContinue).'(default)'
    Report "Microsoft $app" ([bool]$clsid) $(if ($clsid) { "Registered ($ver)" } else { 'Not installed / COM server not registered' })
}

$results | Format-Table -AutoSize | Out-String -Width 200 | Write-Output
$out = Join-Path $PSScriptRoot '..\toolchain-report.txt'
$results | Format-Table -AutoSize | Out-String -Width 200 | Set-Content -Encoding UTF8 $out
Write-Output "Saved to $out"
