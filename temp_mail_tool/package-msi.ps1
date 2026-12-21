[CmdletBinding()]
param(
    [string]$WixExe = (Join-Path $env:USERPROFILE '.dotnet\tools\wix.exe')
)

$ErrorActionPreference = 'Stop'
$ProjectRoot = Split-Path -Parent $MyInvocation.MyCommand.Path
$DistDir = Join-Path $ProjectRoot 'dist'
$ExePath = Join-Path $DistDir 'TempMailTool.exe'
$WxsPath = Join-Path $ProjectRoot 'installer\TempMailTool.wxs'
$InstallerDir = Join-Path $ProjectRoot 'installer'
$MsiPath = Join-Path $DistDir 'TempMailTool.msi'

if (-not (Test-Path -LiteralPath $ExePath -PathType Leaf)) {
    throw "Built app not found: $ExePath. Run build.bat first."
}
if (-not (Test-Path -LiteralPath $WixExe -PathType Leaf)) {
    throw "WiX Toolset CLI not found: $WixExe. Install it with: dotnet tool install --global wix --version 4.0.5"
}

$CMakeLists = Get-Content -LiteralPath (Join-Path $ProjectRoot 'CMakeLists.txt') -Raw
$VersionMatch = [regex]::Match($CMakeLists, 'project\(TempMailTool\s+VERSION\s+([0-9]+\.[0-9]+\.[0-9]+)')
if (-not $VersionMatch.Success) {
    throw 'Could not read the TempMailTool version from CMakeLists.txt.'
}
$ProductVersion = $VersionMatch.Groups[1].Value

Push-Location $InstallerDir
try {
    & $WixExe build 'TempMailTool.wxs' `
        -d "ProductVersion=$ProductVersion" `
        -d "BuildOutputDir=$DistDir" `
        -arch x64 `
        -o $MsiPath
    $WixExitCode = $LASTEXITCODE
    if ($WixExitCode -ne 0) {
        $Message = "WiX MSI build failed with exit code $WixExitCode."
        Write-Output "::error title=MSI packaging::$Message"
        throw $Message
    }
}
finally {
    Pop-Location
}

if (-not (Test-Path -LiteralPath $MsiPath -PathType Leaf)) {
    throw "WiX returned success but the MSI was not created: $MsiPath"
}

Write-Output "[OK] MSI created: $MsiPath"
