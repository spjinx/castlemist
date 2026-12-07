<#
.SYNOPSIS
    The externals lock (tools/setup/externals.lock.json): reading it and checking a tree against it.

.DESCRIPTION
    Dot-sourced by tools/setup/fetch_externals.ps1 and tools/gate/run_gate.ps1, so both compute
    a library's tree digest the same way:

        SHA-256 of the UTF-8 text made of one line "<sha256 of the file>  <path>`n" per file,
        paths relative to the library folder with '/' separators, sorted ordinally, files
        under a .git folder left out.

    Every file counts, build output and editor folders included: an extra header in an include
    path changes what compiles just as much as an edited one.
#>

function Get-FileSha256([string]$Path) {
    (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash.ToLowerInvariant()
}

# @{ sha256 = <tree digest>; files = <count> } of the folder $Dir.
function Get-TreeDigest([string]$Dir) {
    $root = (Get-Item -LiteralPath $Dir -Force).FullName.TrimEnd('\') + '\'
    $rows = New-Object System.Collections.Generic.List[string]
    $rels = New-Object System.Collections.Generic.List[string]
    $hashes = @{}
    foreach ($f in @(Get-ChildItem -LiteralPath $Dir -Recurse -File -Force)) {
        $rel = $f.FullName.Substring($root.Length).Replace('\', '/')
        if ($rel -match '(^|/)\.git/') { continue }
        $rels.Add($rel)
        $hashes[$rel] = Get-FileSha256 $f.FullName
    }
    $sorted = $rels.ToArray()
    [Array]::Sort($sorted, [StringComparer]::Ordinal)
    $sb = New-Object System.Text.StringBuilder
    foreach ($r in $sorted) { [void]$sb.Append($hashes[$r]).Append('  ').Append($r).Append("`n") }
    $bytes = (New-Object System.Text.UTF8Encoding $false).GetBytes($sb.ToString())
    $sha = [Security.Cryptography.SHA256]::Create()
    try { $digest = -join ($sha.ComputeHash($bytes) | ForEach-Object { $_.ToString('x2') }) } finally { $sha.Dispose() }
    return @{ sha256 = $digest; files = $sorted.Count }
}

function Read-ExternalsLock([string]$Path) {
    if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) { throw "no externals lock at $Path" }
    $lock = Get-Content -LiteralPath $Path -Raw -Encoding UTF8 | ConvertFrom-Json
    if ($lock.schema -ne 'castlemist.externals-lock/1') { throw "$Path is not a castlemist.externals-lock/1 file" }
    return $lock
}

# What the folder $Dir holds against the lock entry $Lib: @{ present; sha256; files; matches }.
function Test-LockedTree([string]$Dir, $Lib) {
    if (-not (Test-Path -LiteralPath $Dir -PathType Container)) {
        return [ordered]@{ present = $false; matches = $false }
    }
    $t = Get-TreeDigest $Dir
    return [ordered]@{ present = $true; sha256 = $t.sha256; files = $t.files
                       matches = ($t.sha256 -eq $Lib.tree_sha256 -and $t.files -eq [int]$Lib.files) }
}
