<#
.SYNOPSIS
    Downloads the third-party libraries castlemist builds against into external/, checked
    against tools/setup/externals.lock.json.

.DESCRIPTION
    Every library comes from an immutable URL (a commit archive, not a branch or a tag) and
    lands in the exact folder name cmake/Externals.cmake checks for. The lock pins three
    things per library, and nothing is used until they match:

      sha256       the downloaded archive (or each raw file), checked before it is unpacked;
      tree_sha256  the unpacked folder (tools/setup/externals_lock.ps1, Get-TreeDigest),
      files        and its file count, checked before it is moved into place.

    A library already present is checked the same way. One that matches is left alone; one
    that does not stops the script with its digest, so a drifted or edited copy is never
    silently kept. -Replace downloads it again over the mismatched copy. -Verify only checks.

    jpegcfg/ is tracked in git and needs nothing; cmake/Externals.cmake always uses the
    source tree's own copy.

    Every fetched file is stamped with the current time. Expand-Archive keeps
    each zip entry's own date (json.hpp came out dated 2025-04-11), so a header
    restored over a newer one looked older than every object built against the
    old one and ninja rebuilt nothing: stale objects then mixed two versions of
    the same inline functions (an ODR mismatch that crashed a test). After a
    re-fetch, build every existing tree once with --clean-first anyway.

    -WithBgfx also clones the bgfx / bx / bimg trio matching Guild Wars 2
    (needs git). Without them castlemist still builds and hides the optional
    "Game 1:1" render mode. CMake looks for the trio in CASTLEMIST_EXTERNAL_DIR.
    Their commits are pinned below, outside the archive lock.

    Exit code: 0 every library matches the lock, 1 one does not (or a download failed).

.EXAMPLE
    powershell -ExecutionPolicy Bypass -File tools\setup\fetch_externals.ps1

.EXAMPLE
    powershell -ExecutionPolicy Bypass -File tools\setup\fetch_externals.ps1 -Dest C:\src\castlemist-external -Verify
#>
param(
    [string]$Dest = (Join-Path $PSScriptRoot '..\..\external'),
    [string]$LockFile = (Join-Path $PSScriptRoot 'externals.lock.json'),
    # Download again any library whose present copy does not match the lock.
    [switch]$Replace,
    # Check only: download nothing.
    [switch]$Verify,
    # Populate just the two AVIF libraries for an existing checkout or separate AVIF root.
    [switch]$AvifOnly,
    [switch]$WithBgfx
)

$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'  # Invoke-WebRequest is ~10x faster without the progress bar
[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12

. (Join-Path $PSScriptRoot 'externals_lock.ps1')

# Relative paths are taken from PowerShell's current location, not the process's.
$Dest = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Dest)
$LockFile = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($LockFile)
$lock = Read-ExternalsLock $LockFile
if (-not $Verify) { New-Item -ItemType Directory -Force -Path $Dest | Out-Null }
$tmp = Join-Path ([IO.Path]::GetTempPath()) ("castlemist-ext-" + [Guid]::NewGuid().ToString('N'))

# Stamp every file under $Path with the current time, so a build that already
# compiled against an older copy sees the fetched files as changed.
function Set-FetchTime([string]$Path) {
    $now = Get-Date
    Get-ChildItem -LiteralPath $Path -Recurse -File -Force | ForEach-Object { $_.LastWriteTime = $now }
}

function Assert-Sha256([string]$Path, [string]$Expected, [string]$What) {
    $got = Get-FileSha256 $Path
    if ($got -ne $Expected) { throw "$What`: sha256 $got, the lock says $Expected (download changed or tampered with)" }
}

function Assert-Tree([string]$Dir, $Lib) {
    $t = Get-TreeDigest $Dir
    if ($t.sha256 -ne $Lib.tree_sha256 -or $t.files -ne [int]$Lib.files) {
        throw "$($Lib.folder): unpacked tree sha256 $($t.sha256) ($($t.files) files), the lock says $($Lib.tree_sha256) ($($Lib.files) files)"
    }
}

# Downloads, checks and unpacks one library into a folder under $tmp; returns that folder.
function Get-Locked($Lib) {
    $work = Join-Path $tmp $Lib.folder
    New-Item -ItemType Directory -Force -Path $work | Out-Null
    if ($Lib.kind -eq 'zip') {
        $zip = Join-Path $tmp ($Lib.folder + '.zip')
        Invoke-WebRequest -Uri $Lib.url -OutFile $zip -UseBasicParsing
        Assert-Sha256 $zip $Lib.sha256 "$($Lib.folder) archive"          # before it is unpacked
        $unz = Join-Path $work 'unz'
        Expand-Archive -LiteralPath $zip -DestinationPath $unz -Force
        $tops = @(Get-ChildItem -LiteralPath $unz -Force)
        if ($tops.Count -ne 1 -or -not $tops[0].PSIsContainer) { throw "$($Lib.folder): the archive has no single top folder" }
        $out = $tops[0].FullName
    } elseif ($Lib.kind -eq 'files') {
        $out = Join-Path $work 'files'
        New-Item -ItemType Directory -Force -Path $out | Out-Null
        foreach ($p in $Lib.file_sha256.PSObject.Properties) {
            $f = Join-Path $out $p.Name
            Invoke-WebRequest -Uri ($Lib.url + '/' + $p.Name) -OutFile $f -UseBasicParsing
            Assert-Sha256 $f $p.Value "$($Lib.folder)/$($p.Name)"
        }
    } else {
        throw "$($Lib.folder): unknown kind '$($Lib.kind)' in the lock"
    }
    Assert-Tree $out $Lib                                                 # before it is moved into place
    return $out
}

# A git checkout of one exact commit (shallow).
function Get-Commit([string]$Folder, [string]$Repo, [string]$Sha) {
    $target = Join-Path $Dest $Folder
    if (Test-Path -LiteralPath (Join-Path $target 'src')) {
        $head = "$(git -C $target rev-parse HEAD 2>$null)".Trim()
        if ($head -ne $Sha) {
            $fetch = "powershell -ExecutionPolicy Bypass -File tools/setup/fetch_externals.ps1 -WithBgfx -Dest `"$Dest`""
            throw ("$Folder is at '$head' but requires $Sha. Move '$target' to a backup location, " +
                   "then run from the castlemist checkout:`n  $fetch`n" +
                   "-Replace does not replace these Git checkouts.")
        }
        Write-Host "  ok       $Folder"; return
    }
    Write-Host "  cloning  $Folder @ $($Sha.Substring(0, 10))"
    git init -q $target
    # bgfx's 3rdparty/ tree has paths past Windows' 260-character limit.
    git -C $target config core.longpaths true
    git -C $target fetch -q --depth 1 $Repo $Sha
    git -C $target checkout -q FETCH_HEAD
    if ($LASTEXITCODE -ne 0) { throw "checking out $Folder failed" }
    Set-FetchTime $target
}

Write-Host "Checking castlemist's libraries in $Dest against $LockFile"
$bad = New-Object System.Collections.Generic.List[string]
try {
    foreach ($lib in $lock.libraries) {
        if ($AvifOnly -and $lib.folder -notmatch '^(libavif|dav1d)-') { continue }
        $target = Join-Path $Dest $lib.folder
        $have = Test-LockedTree $target $lib
        if ($have.matches) { Write-Host "  ok       $($lib.folder)"; continue }
        if ($have.present) {
            $msg = "$($lib.folder) does not match the lock: tree sha256 $($have.sha256) ($($have.files) files), the lock says $($lib.tree_sha256) ($($lib.files) files)"
            if ($Verify -or -not $Replace) { Write-Host "  MISMATCH $msg"; $bad.Add($msg); continue }
            Write-Host "  replace  $($lib.folder) (it did not match the lock)"
        } elseif ($Verify) {
            Write-Host "  MISSING  $($lib.folder)"; $bad.Add("$($lib.folder) is missing"); continue
        } else {
            Write-Host "  fetching $($lib.folder) @ $(if ($lib.commit) { $lib.commit.Substring(0, 10) } else { $lib.version })"
        }
        $out = Get-Locked $lib
        if (Test-Path -LiteralPath $target) { Remove-Item -LiteralPath $target -Recurse -Force }
        Move-Item -LiteralPath $out -Destination $target
        Set-FetchTime $target   # Expand-Archive kept the zip entries' old dates
        $check = Test-LockedTree $target $lib
        if (-not $check.matches) { throw "$($lib.folder) changed while it was moved into place" }
    }

    if ($WithBgfx -and -not $Verify) {
        if (-not (Get-Command git -ErrorAction SilentlyContinue)) { throw '-WithBgfx needs git on PATH' }
        Get-Commit 'bgfx' 'https://github.com/bkaradzic/bgfx' '2529e1abc7fbc26a2fe5344d6f607055bfb63323'
        Get-Commit 'bx'   'https://github.com/bkaradzic/bx'   'e7ede513dc8b90386960587e348c73b241f7735d'
        Get-Commit 'bimg' 'https://github.com/bkaradzic/bimg' '2afa64c14c1e3dd5d28412ee03bee0dfe7242f03'
    }
}
catch {
    Write-Host "FAILED: $($_.Exception.Message)"
    $bad.Add($_.Exception.Message)
}
finally {
    if (Test-Path -LiteralPath $tmp) { Remove-Item -LiteralPath $tmp -Recurse -Force -ErrorAction SilentlyContinue }
}
if ($bad.Count) {
    Write-Host ''
    Write-Host "External setup failed ($($bad.Count) problems)."
    if (-not $Verify) {
        Write-Host 'For archive lock mismatches, re-run with -Replace or fetch into an empty -Dest.'
    }
    exit 1
}
if (-not $Verify) {
    Write-Host 'Done. Next: cmake --preset debug'
    Write-Host 'If anything was fetched over an earlier copy, build each existing tree once with'
    Write-Host '  cmake --build build/<preset> --clean-first'
    Write-Host 'so no object compiled against the old headers survives.'
} else {
    Write-Host 'Every library matches the lock.'
}
exit 0
