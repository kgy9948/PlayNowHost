# PlayNow Host updater: swaps in the new version next to this script and rolls back if it does not start.
#
# Layout:  <install>\update\new\scripts\playnow-update.ps1   (this file, from the verified release zip)
#          <install>\update\new\...                          (the new version)
#          <install>\update\backup\...                       (the files it replaces, for rollback)
#          <install>\update\result.json                      (progress and result, read by PlayNow Host / PlayNow PC)
# config\ (apps.json, credentials, pairings, settings) is never touched.
# Started by PlayNow Host (as SYSTEM, through a one-shot scheduled task) or by PlayNow PC (after one admin prompt).

$ErrorActionPreference = 'Stop'
$src = Split-Path -Parent $PSScriptRoot                 # <install>\update\new
$dir = Split-Path -Parent (Split-Path -Parent $src)     # <install>
$upd = Join-Path $dir 'update'
$bak = Join-Path $upd 'backup'
$result = Join-Path $upd 'result.json'
$svc = 'PlayNowHostService'
$task = 'PlayNowHostUpdate'

function Write-Result($state, $msg, $from, $to) {
    $o = [ordered]@{ state = $state; message = $msg; from = $from; to = $to; time = (Get-Date).ToString('o') }
    [IO.File]::WriteAllText($result, ($o | ConvertTo-Json), (New-Object Text.UTF8Encoding($false)))
}
function Get-Ver($root) {
    try { return (Get-Content (Join-Path $root 'config\playnow-status.json') -Raw | ConvertFrom-Json).version } catch { return '' }
}
function Stop-Host {
    try { Stop-Service $svc -Force -ErrorAction Stop } catch { }
    for ($i = 0; $i -lt 30; $i++) {
        if (-not (Get-Process playnowhost -ErrorAction SilentlyContinue | Where-Object { $_.Path -like "$dir\*" })) { return }
        Start-Sleep 1
    }
    Get-Process playnowhost -ErrorAction SilentlyContinue | Where-Object { $_.Path -like "$dir\*" } | Stop-Process -Force
    Start-Sleep 1
}
function Test-Started {
    # healthy = the service runs and PlayNow Host writes a fresh status file within 40 s
    $t0 = Get-Date
    for ($i = 0; $i -lt 40; $i++) {
        Start-Sleep 1
        $f = Join-Path $dir 'config\playnow-status.json'
        if ((Get-Process playnowhost -ErrorAction SilentlyContinue | Where-Object { $_.Path -like "$dir\*" }) -and (Test-Path $f) -and ((Get-Item $f).LastWriteTime -gt $t0)) { return $true }
    }
    return $false
}
function Copy-Tree($from, $to) {
    & robocopy.exe $from $to /E /R:2 /W:1 /XD config update /NFL /NDL /NJH /NJS /NP | Out-Null
    if ($LASTEXITCODE -ge 8) { throw "copy failed ($LASTEXITCODE)" }
}

& schtasks.exe /delete /tn $task /f 2>$null | Out-Null
$from = Get-Ver $dir
$to = ''
try { $to = (Get-Item (Join-Path $src 'playnowhost.exe')).VersionInfo.ProductVersion } catch { }
if (-not (Test-Path (Join-Path $src 'playnowhost.exe'))) { Write-Result 'failed' 'package is incomplete' $from $to; exit 2 }

try {
    Write-Result 'installing' 'stopping PlayNow Host' $from $to
    Stop-Host
    if (Test-Path $bak) { Remove-Item $bak -Recurse -Force }
    New-Item -ItemType Directory $bak | Out-Null
    Copy-Tree $dir $bak
    Write-Result 'installing' 'copying files' $from $to
    Copy-Tree $src $dir
    Write-Result 'installing' 'starting PlayNow Host' $from $to
    Start-Service $svc
    if (-not (Test-Started)) { throw 'the new version did not start' }
    $to = Get-Ver $dir
    Write-Result 'done' 'updated' $from $to
    exit 0
}
catch {
    $err = $_.Exception.Message
    try {
        Stop-Host
        if (Test-Path $bak) { Copy-Tree $bak $dir }
        Start-Service $svc -ErrorAction SilentlyContinue
        Write-Result 'failed' "$err; the previous version was restored" $from $to
    }
    catch { Write-Result 'failed' "$err; restoring failed: $($_.Exception.Message)" $from $to }
    exit 1
}
