param(
    [string]$HostExePath = "",
    [string]$ExtensionId = "nkblfafodcofjjpaefgpfmpilffahfaf",
    [switch]$Uninstall
)

$ErrorActionPreference = "Stop"

$scriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$repoRoot = Split-Path -Parent $scriptDir

if (-not $HostExePath) {
    $cand64 = Join-Path $repoRoot "build\x64\OpenDMHost.exe"
    $cand86 = Join-Path $repoRoot "build\x86\OpenDMHost.exe"
    $candSame = Join-Path $repoRoot "OpenDMHost.exe"
    if (Test-Path $cand64) { $HostExePath = $cand64 }
    elseif (Test-Path $cand86) { $HostExePath = $cand86 }
    elseif (Test-Path $candSame) { $HostExePath = $candSame }
}

$regPaths = @(
    "HKCU:\Software\Google\Chrome\NativeMessagingHosts\com.opendm.host",
    "HKCU:\Software\Microsoft\Edge\NativeMessagingHosts\com.opendm.host",
    "HKCU:\Software\BraveSoftware\Brave-Browser\NativeMessagingHosts\com.opendm.host",
    "HKCU:\Software\CocCoc\Browser\NativeMessagingHosts\com.opendm.host",
    "HKCU:\Software\Chromium\NativeMessagingHosts\com.opendm.host",
    "HKCU:\Software\Vivaldi\NativeMessagingHosts\com.opendm.host",
    "HKCU:\Software\Opera Software\Opera Stable\NativeMessagingHosts\com.opendm.host"
)

$manifestDir = Join-Path $env:APPDATA "OpenDM"
$chromiumManifest = Join-Path $manifestDir "com.opendm.host.json"
$firefoxManifest = Join-Path $manifestDir "com.opendm.host.firefox.json"
$firefoxReg = "HKCU:\Software\Mozilla\NativeMessagingHosts\com.opendm.host"

if ($Uninstall) {
    foreach ($rp in ($regPaths + $firefoxReg)) {
        if (Test-Path $rp) {
            Remove-Item -Path $rp -Force
            Write-Output "Removed $rp"
        }
    }
    if (Test-Path $chromiumManifest) { Remove-Item $chromiumManifest -Force }
    if (Test-Path $firefoxManifest) { Remove-Item $firefoxManifest -Force }
    Write-Output "OpenDM browser integration uninstalled."
    exit 0
}

if (-not $HostExePath -or -not (Test-Path $HostExePath)) {
    throw "OpenDMHost.exe not found. Build OpenDM first or pass -HostExePath."
}

$HostExePath = (Resolve-Path $HostExePath).Path
New-Item -ItemType Directory -Path $manifestDir -Force | Out-Null

$chromiumJson = @{
    name = "com.opendm.host"
    description = "OpenDM Native Messaging Host"
    path = $HostExePath
    type = "stdio"
    allowed_origins = @("chrome-extension://$ExtensionId/")
} | ConvertTo-Json -Depth 4

$firefoxJson = @{
    name = "com.opendm.host"
    description = "OpenDM Native Messaging Host"
    path = $HostExePath
    type = "stdio"
    allowed_extensions = @("opendm@local")
} | ConvertTo-Json -Depth 4

[System.IO.File]::WriteAllText($chromiumManifest, $chromiumJson, [System.Text.UTF8Encoding]::new($false))
[System.IO.File]::WriteAllText($firefoxManifest, $firefoxJson, [System.Text.UTF8Encoding]::new($false))

foreach ($rp in $regPaths) {
    New-Item -Path $rp -Force | Out-Null
    Set-ItemProperty -Path $rp -Name "(Default)" -Value $chromiumManifest
    Write-Output "Registered $rp -> $chromiumManifest"
}

New-Item -Path $firefoxReg -Force | Out-Null
Set-ItemProperty -Path $firefoxReg -Name "(Default)" -Value $firefoxManifest
Write-Output "Registered $firefoxReg -> $firefoxManifest"
Write-Output "Done. Note: load extension\ in chrome://extensions (Developer Mode) and re-run with -ExtensionId <your_id>."
