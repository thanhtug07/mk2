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

$OriginalErrorActionPreference = $ErrorActionPreference
$WixOutput = @()
Push-Location $InstallerDir
try {
    # WiX writes some diagnostics to stderr. Capture both streams so the
    # failure reason remains visible in the Actions check annotations.
    $ErrorActionPreference = 'Continue'
    $ExtensionOutput = @(& $WixExe extension add --global 'WixToolset.UI.wixext/4.0.5' 2>&1)
    $ExtensionExitCode = $LASTEXITCODE
    foreach ($line in $ExtensionOutput) {
        Write-Output ([string]$line)
    }
    if ($ExtensionExitCode -ne 0) {
        $Message = "Could not install the WiX UI extension (exit code $ExtensionExitCode)."
        foreach ($line in @($ExtensionOutput | ForEach-Object { [string]$_ } | Select-Object -Last 8)) {
            $SafeLine = $line.Replace('%', '%25').Replace("`r", '%0D').Replace("`n", '%0A')
            Write-Output "::error title=MSI UI extension::$SafeLine"
        }
        Write-Output "::error title=MSI packaging::$Message"
        throw $Message
    }
    $WixOutput = @(& $WixExe build 'TempMailTool.wxs' `
        -d "ProductVersion=$ProductVersion" `
        -d "BuildOutputDir=$DistDir" `
        -ext WixToolset.UI.wixext `
        -arch x64 `
        -o $MsiPath 2>&1)
    $WixExitCode = $LASTEXITCODE
    foreach ($line in $WixOutput) {
        Write-Output ([string]$line)
    }
    if ($WixExitCode -ne 0) {
        $Diagnostics = @($WixOutput | ForEach-Object { [string]$_ } | Select-Object -Last 8)
        foreach ($line in $Diagnostics) {
            $SafeLine = $line.Replace('%', '%25').Replace("`r", '%0D').Replace("`n", '%0A')
            Write-Output "::error title=MSI build output::$SafeLine"
        }
        $Message = "WiX MSI build failed with exit code $WixExitCode."
        Write-Output "::error title=MSI packaging::$Message"
        throw $Message
    }
}
finally {
    $ErrorActionPreference = $OriginalErrorActionPreference
    Pop-Location
}

if (-not (Test-Path -LiteralPath $MsiPath -PathType Leaf)) {
    throw "WiX returned success but the MSI was not created: $MsiPath"
}

Write-Output "[OK] MSI created: $MsiPath"
