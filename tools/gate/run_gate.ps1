<#
.SYNOPSIS
    Runs a castlemist verification gate at one commit and writes a JSON and a Markdown report.

.DESCRIPTION
    docs/testing.md ("Verification gates") describes the gates. This script runs two of them:

      -Mode datafree   The Data-free gate. Builds the commit with no game data reachable:
                       GW2_TEST_DAT, GW2_TEST_INDEX_DB, GW2_TEST_TEMPLATE, GW2_TEST_EXE,
                       GW2_BINK_DLL, GW2_TEST_ARCDPS_LOG, GW2_TEST_ORACLE_EXE and
                       GW2_TEST_ORACLE_TEMPLATE are cleared, the harness runs with
                       CM_TEST_GATE=datafree (so the fixtures never look in their default
                       places either), and only "data" and "opt-in" skips are accepted.
      -Mode realdata   The Real Data gate. Needs the first six set to existing files
                       (GW2_TEST_EXE is the installed client; GW2_TEST_TEMPLATE need not be
                       made from it). GW2_TEST_ORACLE_EXE and GW2_TEST_ORACLE_TEMPLATE are
                       optional: a frozen exe and the Ghidra template made from it, set both
                       or neither; when set they are checked and recorded like the others and
                       the generator's oracle test runs. Only "opt-in" skips are accepted.
                       Its report is separate.

    By default the commit is exported with `git archive` into a new folder and built there,
    in a fresh build tree, so what is tested is exactly the recorded SHA: uncommitted changes,
    ignored files (CMakeUserPresets.json) and dumps/ are not part of it. Only such a run
    certifies the SHA. -InPlace tests the working tree itself; its report is DIAGNOSTIC and
    says so, because ignored inputs and edits made during the run are not part of the SHA.

    Every library in external/ must match tools/setup/externals.lock.json (the tested
    revision's copy): the runner checks each one's tree digest before configuring.
    tools/setup/fetch_externals.ps1 -Dest <dir> fetches a matching copy.

    The report records the SHA; this runner's own digest and whether it is the tested
    revision's; the gcc, cmake, ninja, ctest, git, Python, rustc and cargo versions, the Slint
    release the tested tree pins (cmake/Slint.cmake) and whether the Rust GNU target it needs
    is installed; the CASTLEMIST_SLINT_SHELL it configured with (-SlintShell, ON by default);
    the MSYS2 package set
    (pacman -Q); the compiler, flags and options CMake resolved; each external library's tree
    digest against the lock; the real-data inputs (Real Data gate only); the per-suite
    pass/fail/skip counts with every skip reason; the unique-case coverage of every test
    executable built; the test groups CMake did not register and why; and the verdict.

    Every outcome, a failed launch or an unreadable file included, goes through one
    finalization that writes both reports, once the output folder is claimed.

    Exit code: 0 pass, 1 fail, 2 the gate could not run (bad arguments, an input that does not
    match, a configure or build failure, a runner error).

.EXAMPLE
    powershell -ExecutionPolicy Bypass -File tools\gate\run_gate.ps1 -ExternalDir C:\src\castlemist-external

.EXAMPLE
    $env:GW2_TEST_DAT = '<Guild Wars 2>\Gw2.dat'   # and the other inputs
    powershell -ExecutionPolicy Bypass -File tools\gate\run_gate.ps1 -Mode realdata -ExternalDir ...
#>
param(
    [ValidateSet('datafree', 'realdata')]
    [string]$Mode = 'datafree',
    # The commit to test (anything `git rev-parse` takes).
    [string]$Rev = 'HEAD',
    # CASTLEMIST_EXTERNAL_DIR: the third-party trees (external/README.md). Default: <repo>/external.
    [string]$ExternalDir = '',
    # Where the source export, build tree, logs and reports go; it must not exist yet.
    # Default: <repo>/build/gate/<mode>-<sha>-<time>.
    [string]$OutDir = '',
    [string]$Preset = 'debug',
    [int]$Jobs = 8,
    # The MSYS2 ucrt64 bin folder (gcc, cmake, ninja, ctest, python), put first on PATH.
    [string]$Msys2Bin = 'C:\msys64\ucrt64\bin',
    # The folder with cargo and rustc (rustup's), put last on PATH: the browser shell
    # builds Slint's Rust core. Empty: %USERPROFILE%\.cargo\bin.
    [string]$CargoBin = '',
    # CASTLEMIST_SLINT_SHELL for the tested tree (AUTO, ON or OFF; trees with
    # cmake/Slint.cmake only). ON by default, so the gate tests the shell that ships:
    # without Rust the configure fails instead of AUTO quietly building the classic
    # window only. Recorded in the report.
    [ValidateSet('AUTO', 'ON', 'OFF')]
    [string]$SlintShell = 'ON',
    # Accept "device" skips (no window or D3D11 device), for a runner without one. Recorded in the report.
    [switch]$AllowDeviceSkips,
    # Test the working tree in place rather than a `git archive` of the commit (a diagnostic run).
    [switch]$InPlace,
    # The folder under which the gate makes its own TMP/TEMP folder (a new, uniquely named child it
    # owns and removes after a pass; the folder itself is never removed or cleaned). Default: the
    # system temp folder.
    [string]$TempDir = '',
    # After a pass, remove the runner's own source export and build tree under
    # -OutDir and keep the reports, logs and gate_config.json.
    [switch]$CleanOnPass
)

$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
$utf8 = New-Object System.Text.UTF8Encoding $false
$maxTempDir = 100   # characters, for the run's own temp folder (see the TMP/TEMP block)
$started = (Get-Date).ToUniversalTime()
$runId = [Guid]::NewGuid().ToString('N')

# ------------------------------------------------------------------ helpers --

function Write-Utf8([string]$Path, [string]$Text) { [IO.File]::WriteAllText($Path, $Text, $utf8) }

# A path the caller gave, resolved against PowerShell's current location (not the process's, which
# Set-Location does not move), so a relative -ExternalDir or GW2_TEST_DAT means what it says.
function Resolve-UserPath([string]$p) { $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($p) }

# One argument as the MSVC runtime parses it back (quotes, and backslashes before a quote, escaped).
function ConvertTo-Arg([string]$a) {
    if ($a -eq '') { return '""' }
    if ($a -notmatch '[\s"]') { return $a }
    $o = '"'; $bs = 0
    foreach ($c in $a.ToCharArray()) {
        if ($c -eq '\') { $bs++; continue }
        if ($c -eq '"') { $o += ('\' * (2 * $bs + 1)) + '"'; $bs = 0; continue }
        $o += ('\' * $bs) + $c; $bs = 0
    }
    return $o + ('\' * (2 * $bs)) + '"'
}

# Runs a native program with stdout and stderr in one log; returns its exit code. Start-Process
# rather than the call operator: Windows PowerShell 5.1 turns native stderr into errors. A program
# that cannot be started throws, and the finalization reports it.
function Invoke-Logged([string]$Exe, [string[]]$ArgList, [string]$Log, [string]$WorkDir) {
    $line = ($ArgList | ForEach-Object { ConvertTo-Arg $_ }) -join ' '
    $err = "$Log.stderr"
    $sp = @{ FilePath = $Exe; WorkingDirectory = $WorkDir; NoNewWindow = $true; PassThru = $true
             RedirectStandardOutput = $Log; RedirectStandardError = $err }
    if ($line) { $sp.ArgumentList = $line }
    $p = Start-Process @sp
    $null = $p.Handle   # keeps ExitCode readable after the wait
    $p.WaitForExit()
    if ((Test-Path -LiteralPath $err) -and (Get-Item -LiteralPath $err).Length -gt 0) {
        Add-Content -LiteralPath $Log -Value (Get-Content -LiteralPath $err -Raw) -Encoding UTF8
    }
    Remove-Item -LiteralPath $err -ErrorAction SilentlyContinue
    return $p.ExitCode
}

# First line of a tool's version output, or "" when it is not there.
function Get-ToolVersion([string]$Exe, [string[]]$ArgList = @('--version')) {
    $cmd = Get-Command $Exe -ErrorAction SilentlyContinue
    if (-not $cmd) { return [ordered]@{ path = ''; version = 'not found' } }
    $old = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
    try { $out = & $cmd.Source @ArgList 2>$null | Select-Object -First 1 } finally { $ErrorActionPreference = $old }
    return [ordered]@{ path = $cmd.Source; version = "$out".Trim() }
}

# A file's identity: size and time always, SHA-256 when it is small enough to hash quickly.
function Get-FileIdentity([string]$Path, [long]$HashLimit = 64MB) {
    if (-not $Path) { return [ordered]@{ path = ''; exists = $false } }
    if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) { return [ordered]@{ path = $Path; exists = $false } }
    $f = Get-Item -LiteralPath $Path
    $id = [ordered]@{ path = $f.FullName; exists = $true; bytes = $f.Length
                      modified_utc = $f.LastWriteTimeUtc.ToString('yyyy-MM-ddTHH:mm:ssZ') }
    if ($f.Length -le $HashLimit) { $id.sha256 = Get-FileSha256 $f.FullName }
    elseif ($HashLimit -le 0) { $id.sha256 = 'not hashed' }
    else { $id.sha256 = "not hashed (over $($HashLimit / 1MB) MB)" }
    return $id
}

function Read-Json([string]$Path) { Get-Content -LiteralPath $Path -Raw -Encoding UTF8 | ConvertFrom-Json }

# git.exe in the checkout. (Not named "Git": PowerShell names are case-insensitive, so a function
# called Git would shadow git and call itself.)
function Invoke-Git([string[]]$ArgList, [switch]$AllowFail) {
    $old = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
    try { $out = & git.exe -c safe.directory=* -C $script:Repo @ArgList 2>$null; $code = $LASTEXITCODE } finally { $ErrorActionPreference = $old }
    if ($code -ne 0) { if ($AllowFail) { return $null }; throw "git $($ArgList -join ' ') failed ($code)" }
    return $out
}

# Removes $Dir only when it holds the marker this run wrote there: never a folder this run did not make.
function Remove-OwnedDir([string]$Dir, [string]$Marker) {
    $m = Join-Path $Dir $Marker
    if (-not (Test-Path -LiteralPath $m -PathType Leaf)) { return "kept: no $Marker in it" }
    if ((Get-Content -LiteralPath $m -Raw).Trim() -ne $runId) { return "kept: $Marker names another run" }
    Remove-Item -LiteralPath $Dir -Recurse -Force
    return 'removed'
}

. (Join-Path $PSScriptRoot '..\setup\externals_lock.ps1')

# ---------------------------------------------------------------- state --

$Repo = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..\..')).Path
$problems = New-Object System.Collections.Generic.List[string]   # the gate could not run: exit 2
$reasons = New-Object System.Collections.Generic.List[string]    # it ran and did not pass: exit 1
$phase = [ordered]@{}
$claimed = $false        # this run owns $OutDir (its .gate-run marker holds $runId)
$sha = ''; $short = 'unknown'; $headSha = ''; $branch = ''; $subject = ''; $dirty = $false; $dirtyAfter = $null
$srcDir = ''; $buildDir = ''; $reportDir = ''
$ctestTests = @(); $suites = @(); $coverage = @(); $omitted = @(); $cfgInputs = $null; $cmakeResolved = $null
$externals = [ordered]@{}; $realInputs = [ordered]@{}; $toolchain = [ordered]@{}; $msys2 = [ordered]@{}
$runner = [ordered]@{}; $temp = [ordered]@{}; $inPlaceInputs = $null
$totals = [ordered]@{ ctest_entries = 0; ctest_passed = 0; cases = 0; passed = 0; failed = 0; skipped = 0
                      skipped_unexpected = 0; unique_cases = 0; declared_repeats = 0 }
$dataVars = @('GW2_TEST_DAT', 'GW2_TEST_INDEX_DB', 'GW2_TEST_TEMPLATE', 'GW2_TEST_EXE',
              'GW2_BINK_DLL', 'GW2_TEST_ARCDPS_LOG')
# Real-data inputs the Real Data gate takes when given and does not need: the template generator's
# Ghidra oracle, a frozen pair (review R26 M1). Not opt-in variables, which every gate clears.
$optionalDataVars = @('GW2_TEST_ORACLE_EXE', 'GW2_TEST_ORACLE_TEMPLATE')
# The opt-in runs' switches and outputs (review R25 L3: an inherited GW2_CLUE_ANALYSIS would
# run the slow sibling analysis, and GW2_CLUE_SAMPLE_OUT write a file, in an ordinary gate run;
# review W1 L3: GW2_WEAPON_ANALYSIS an archive-wide read, as are the GW2_LABEL64_* runs).
# tests/gate_opt_in_vars.cmake checks that every switch a SKIP_OPT_IN reads is here.
$optInVars = @('CM_WORLD_EXPORT_SMOKE_DIR', 'CM_WORLD_EXPORT_MEASURE', 'CM_ZONE_SAMPLES',
               'GW2_CLUE_ANALYSIS', 'GW2_CLUE_ANALYSIS_STRIDE', 'GW2_CLUE_SAMPLE_OUT',
               'GW2_LABEL64_ANALYSIS', 'GW2_LABEL64_STRIDE', 'GW2_LABEL64_OUT',
               'GW2_WEAPON_ANALYSIS', 'CM_EMOTE_CENSUS', 'CM_SKILL_SOUND_CENSUS', 'CM_CHAR_EDITOR_SHOTS', 'CM_CHAR_EDITOR_LOOKS', 'CM_RIDER_SHOTS', 'CASTLEMIST_TEXT_CENSUS',
               'CM_ONE_PAGE_LIST', 'CM_ONE_PAGE_OUT')
$gateVars = @('CM_TEST_GATE', 'CM_TEST_REPORT_DIR', 'CM_TEST_NAME', 'CM_TEST_ALLOW_SKIPS', 'CM_TEST_RUN_ID')
$allowedExtra = @()
if ($AllowDeviceSkips) { $allowedExtra += 'device' }

try {
    # --------------------------------------------------------------- inputs --
    $sha = "$(Invoke-Git @('rev-parse', '--verify', "$Rev^{commit}"))".Trim()
    $short = $sha.Substring(0, 10)
    $headSha = "$(Invoke-Git @('rev-parse', 'HEAD'))".Trim()
    $dirtyLines = @(Invoke-Git @('status', '--porcelain', '--untracked-files=normal'))
    $dirty = $dirtyLines.Count -gt 0 -and "$dirtyLines".Trim() -ne ''
    $branch = "$(Invoke-Git @('rev-parse', '--abbrev-ref', 'HEAD'))".Trim()
    $subject = "$(Invoke-Git @('log', '-1', '--format=%s', $sha))".Trim()

    # This runner's own identity: the script that decides the verdict is an input too.
    $self = $PSCommandPath
    $helper = Join-Path $PSScriptRoot '..\setup\externals_lock.ps1'
    $runner.path = $self
    $runner.sha256 = Get-FileSha256 $self
    $runner.git_blob = "$(Invoke-Git @('hash-object', '--no-filters', $self))".Trim()
    $runner.helper_sha256 = Get-FileSha256 $helper
    $runner.helper_git_blob = "$(Invoke-Git @('hash-object', '--no-filters', $helper))".Trim()
    $runner.tested_rev_git_blob = "$(Invoke-Git @('rev-parse', "$sha`:tools/gate/run_gate.ps1") -AllowFail)".Trim()
    $runner.tested_rev_helper_git_blob = "$(Invoke-Git @('rev-parse', "$sha`:tools/setup/externals_lock.ps1") -AllowFail)".Trim()
    # Compare against the blob git would store (line endings normalised), not the raw bytes.
    $normal = "$(Invoke-Git @('hash-object', $self))".Trim()
    $normalHelper = "$(Invoke-Git @('hash-object', $helper))".Trim()
    $runner.matches_tested_rev = ($normal -eq $runner.tested_rev_git_blob -and $normalHelper -eq $runner.tested_rev_helper_git_blob)

    if (-not $ExternalDir) { $ExternalDir = Join-Path $Repo 'external' }
    $ExternalDir = Resolve-UserPath $ExternalDir
    if (-not $OutDir) { $OutDir = Join-Path $Repo ("build\gate\$Mode-$short-" + $started.ToString('yyyyMMdd-HHmmss')) }
    $OutDir = Resolve-UserPath $OutDir
    $Msys2Bin = Resolve-UserPath $Msys2Bin
    $tempRoot = if ($TempDir) { Resolve-UserPath $TempDir } else { [IO.Path]::GetFullPath([IO.Path]::GetTempPath()) }

    # Claim the output folder atomically: it must not exist, and of two runs that both create it,
    # only the one whose CreateNew of the marker succeeds owns it. The loser writes nothing there.
    if (Test-Path -LiteralPath $OutDir) { throw [InvalidOperationException]"OutDir $OutDir already exists; a gate always starts from a fresh folder" }
    [void][IO.Directory]::CreateDirectory($OutDir)
    try {
        $fs = [IO.File]::Open((Join-Path $OutDir '.gate-run'), [IO.FileMode]::CreateNew, [IO.FileAccess]::Write)
        try { $b = $utf8.GetBytes($runId); $fs.Write($b, 0, $b.Length) } finally { $fs.Dispose() }
    } catch {
        throw [InvalidOperationException]"OutDir $OutDir was claimed by another run at the same time"
    }
    $claimed = $true
    $reportDir = Join-Path $OutDir 'reports'
    [void][IO.Directory]::CreateDirectory($reportDir)
    $buildDir = Join-Path $OutDir 'build'

    if (Test-Path -LiteralPath $Msys2Bin) { $env:PATH = "$Msys2Bin;$env:PATH" }
    # Rust for the browser shell's Slint: after everything else, so no tool of the MSYS2 toolchain
    # is shadowed. The first configure also downloads the Slint source archive (pinned by SHA-256
    # in cmake/Slint.cmake) and, when cargo's cache lacks them, its crates (pinned by Slint's Cargo.lock).
    if (-not $CargoBin) { $CargoBin = Join-Path $env:USERPROFILE '.cargo\bin' }
    if (Test-Path -LiteralPath $CargoBin) { $env:PATH = "$env:PATH;$CargoBin" }

    # TMP/TEMP: a new child of the temp root that this run creates and owns. Some tests write fixed
    # names under the temp folder (cm_world_export_dat_spirit_vale), which two runs at once on one
    # machine would otherwise share. Only this child is ever removed.
    # The name is short and the whole path is capped: the tests nest folders and content-hash file
    # names under TEMP, and the MinGW runtime does not take paths past 260 characters. A 113-character
    # root plus a 43-character child (157 in all) made one exportgltf path 263 characters long
    # (2026-12-05): exportgltf.key_is_content_not_name checks <TEMP> plus a 106-character tail.
    $tempDirPath = Join-Path $tempRoot ('cmg-' + $runId.Substring(0, 8))
    if ($tempDirPath.Length -gt $maxTempDir) {
        throw [InvalidOperationException]"the temp folder $tempDirPath is $($tempDirPath.Length) characters long; the tests need it to be at most $maxTempDir (pass a shorter -TempDir)"
    }
    if (-not (Test-Path -LiteralPath $tempRoot -PathType Container)) { [void][IO.Directory]::CreateDirectory($tempRoot) }
    New-Item -ItemType Directory -Path $tempDirPath | Out-Null     # no -Force: an existing folder is an error
    Write-Utf8 (Join-Path $tempDirPath '.cm-gate-owner') $runId
    $temp = [ordered]@{ root = $tempRoot; dir = $tempDirPath; owned = $true; cleanup = 'not attempted' }
    $env:TMP = $tempDirPath
    $env:TEMP = $tempDirPath

    # Every variable a test reads to find data or to opt into a long run. The data-free gate
    # clears them all; the Real Data gate keeps the data inputs (as absolute paths) and clears the rest.
    if ($Mode -eq 'datafree') {
        foreach ($v in $dataVars + $optionalDataVars) { Remove-Item "Env:$v" -ErrorAction SilentlyContinue }
    } else {
        $givenOptional = @($optionalDataVars | Where-Object { [Environment]::GetEnvironmentVariable($_) })
        if ($givenOptional.Count -and $givenOptional.Count -ne $optionalDataVars.Count) {
            $problems.Add("$($optionalDataVars -join ' and ') are a pair: set both or neither (only $($givenOptional -join ', ') is set)")
        }
        foreach ($v in $dataVars + $optionalDataVars) {
            $val = [Environment]::GetEnvironmentVariable($v)
            if (-not $val -and $optionalDataVars -contains $v) {
                $realInputs[$v] = [ordered]@{ path = ''; exists = $false; optional = $true; given = '' }
                continue
            }
            if (-not $val) { $problems.Add("$v is not set; the Real Data gate needs it"); $realInputs[$v] = [ordered]@{ path = ''; exists = $false }; continue }
            $abs = Resolve-UserPath $val
            # The archive is tens of GB: size and time only. The others are hashed when small.
            $limit = if ($v -eq 'GW2_TEST_DAT') { 0 } else { 64MB }
            $realInputs[$v] = Get-FileIdentity $abs $limit
            $realInputs[$v].given = $val
            if (-not $realInputs[$v].exists) { $problems.Add("$v=$val does not exist (resolved to $abs)") }
            else { [Environment]::SetEnvironmentVariable($v, $realInputs[$v].path) }   # the tests see the resolved path
        }
    }
    # GW2_TEST_AMAT_DIR: the shader fixtures (tests/amat_fixtures.h), for a tree without
    # tests/data/amat (the public one). Optional. The data-free gate clears it; the Real Data gate
    # passes it on as an absolute folder and records how many files it holds.
    if ($Mode -eq 'datafree') { Remove-Item Env:GW2_TEST_AMAT_DIR -ErrorAction SilentlyContinue }
    elseif ($env:GW2_TEST_AMAT_DIR) {
        $given = $env:GW2_TEST_AMAT_DIR
        $abs = Resolve-UserPath $given
        $id = [ordered]@{ path = $abs; given = $given; optional = $true
                          exists = (Test-Path -LiteralPath $abs -PathType Container) }
        if ($id.exists) { $id.files = @(Get-ChildItem -LiteralPath $abs -Recurse -File).Count; $env:GW2_TEST_AMAT_DIR = $abs }
        else { $problems.Add("GW2_TEST_AMAT_DIR=$given is not a folder (resolved to $abs)") }
        $realInputs['GW2_TEST_AMAT_DIR'] = $id
    }
    foreach ($v in $optInVars + $gateVars) { Remove-Item "Env:$v" -ErrorAction SilentlyContinue }
    $env:CM_TEST_GATE = $Mode
    $env:CM_TEST_REPORT_DIR = $reportDir
    $env:CM_TEST_RUN_ID = $runId
    if ($AllowDeviceSkips) { $env:CM_TEST_ALLOW_SKIPS = 'device' }

    $toolchain = [ordered]@{
        gcc    = Get-ToolVersion 'gcc'
        gxx    = Get-ToolVersion 'g++'
        cmake  = Get-ToolVersion 'cmake'
        ctest  = Get-ToolVersion 'ctest'
        ninja  = Get-ToolVersion 'ninja'
        git    = Get-ToolVersion 'git'
        python = Get-ToolVersion 'python'
        rustc  = Get-ToolVersion 'rustc'
        cargo  = Get-ToolVersion 'cargo'
        rust_gnu_target = 'not checked'
        slint  = 'not read'
        os     = [Environment]::OSVersion.VersionString
        powershell = $PSVersionTable.PSVersion.ToString()
        blender_env = [Environment]::GetEnvironmentVariable('BLENDER')
    }

    # The MSYS2 package set, exactly (pacman -Q, read-only): each name and version can be fetched
    # again from the MSYS2 repository archive.
    $pacman = Join-Path (Split-Path (Split-Path $Msys2Bin -Parent) -Parent) 'usr\bin\pacman.exe'
    if (Test-Path -LiteralPath $pacman -PathType Leaf) {
        $pkgFile = Join-Path $OutDir 'msys2-packages.txt'
        $c = Invoke-Logged $pacman @('-Q') $pkgFile $OutDir
        $pkgs = @(Get-Content -LiteralPath $pkgFile | Where-Object { $_ })
        $key = [ordered]@{}
        foreach ($p in $pkgs) {
            $n = ($p -split ' ')[0]
            if ($n -match '^mingw-w64-ucrt-x86_64-(gcc|gcc-libs|cmake|ninja|python|binutils|crt-git|headers-git|winpthreads(-git)?|libwinpthread(-git)?)$') { $key[$n] = ($p -split ' ', 2)[1] }
        }
        $msys2 = [ordered]@{ pacman = $pacman; exit = $c; packages = $pkgs.Count; list_file = 'msys2-packages.txt'
                             list_sha256 = Get-FileSha256 $pkgFile; toolchain_packages = $key }
        if ($c -ne 0) { $problems.Add("pacman -Q exited $c (msys2-packages.txt)") }
    } else {
        $msys2 = [ordered]@{ pacman = 'not found'; note = "no pacman at $pacman; the package set is not recorded" }
    }

    # ------------------------------------------------------------- source --
    $srcDir = if ($InPlace) { $Repo } else { Join-Path $OutDir 'src' }
    if (-not $InPlace) {
        # The CLI locates the Blender scripts by walking up from its executable.
        $buildDir = Join-Path $srcDir 'build'
    }
    if ($InPlace) {
        if ($dirty) { $reasons.Add('the working tree was tested in place with uncommitted changes, so the result is not one of the recorded SHA') }
        if ($headSha -ne $sha) { $problems.Add("-InPlace tests the checkout, which is at $headSha, not $sha") }
        # Ignored files the build reads that a commit does not carry.
        $up = Join-Path $Repo 'CMakeUserPresets.json'
        $inPlaceInputs = [ordered]@{ cmake_user_presets = (Get-FileIdentity $up) }
    }
    if ($problems.Count -eq 0 -and -not $InPlace) {
        $tarExe = Join-Path $env:SystemRoot 'System32\tar.exe'
        if (-not (Test-Path -LiteralPath $tarExe)) { $tarExe = 'tar' }
        $t = Get-Date
        [void][IO.Directory]::CreateDirectory($srcDir)
        $tarFile = Join-Path $OutDir 'src.tar'
        $c = Invoke-Logged 'git.exe' @('-c', 'safe.directory=*', '-C', $Repo, 'archive', '--format=tar', '-o', $tarFile, $sha) (Join-Path $OutDir 'export.log') $OutDir
        if ($c -eq 0) { $c = Invoke-Logged $tarExe @('-xf', $tarFile, '-C', $srcDir) (Join-Path $OutDir 'export-tar.log') $OutDir }
        Remove-Item -LiteralPath $tarFile -ErrorAction SilentlyContinue
        Write-Utf8 (Join-Path $srcDir '.gate-run') $runId
        $phase['export'] = [ordered]@{ exit = $c; seconds = [math]::Round(((Get-Date) - $t).TotalSeconds, 1) }
        if ($c -ne 0) { $problems.Add("exporting $sha failed (export.log)") }
    }

    # Slint (the browser shell's toolkit) is not in external/: the tested tree pins its release and
    # archive digest in cmake/Slint.cmake, and CMake fetches it into the build tree.
    $slintCmake = Join-Path $srcDir 'cmake\Slint.cmake'
    if (Test-Path -LiteralPath $slintCmake -PathType Leaf) {
        $sc = Get-Content -LiteralPath $slintCmake -Raw
        $sv = if ($sc -match 'set\(CASTLEMIST_SLINT_VERSION\s+([^\s\)]+)') { $Matches[1] } else { '?' }
        $sh = if ($sc -match 'set\(CASTLEMIST_SLINT_SHA256\s+([0-9a-fA-F]+)') { $Matches[1] } else { '?' }
        $toolchain.slint = "$sv (archive sha256 $sh)"
        $rustc = Get-Command rustc -ErrorAction SilentlyContinue
        if ($rustc) {
            $old = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
            try { $libdir = & $rustc.Source --print target-libdir --target x86_64-pc-windows-gnu 2>$null | Select-Object -First 1 } finally { $ErrorActionPreference = $old }
            $toolchain.rust_gnu_target = if ($libdir -and (Test-Path -LiteralPath "$libdir")) { 'installed' } else { 'missing (rustup target add x86_64-pc-windows-gnu)' }
        } else { $toolchain.rust_gnu_target = 'no rustc on PATH' }
    } else { $toolchain.slint = 'none (the tested tree has no cmake/Slint.cmake)' }

    # ---------------------------------------------------------- externals --
    # The tested revision's lock decides what external/ must hold; jpegcfg is the tested tree's own.
    if ($problems.Count -eq 0) {
        $lockPath = Join-Path $srcDir 'tools\setup\externals.lock.json'
        $externals = [ordered]@{ dir = $ExternalDir; lock_file = $lockPath; libraries = [ordered]@{} }
        try { $lock = Read-ExternalsLock $lockPath; $externals.lock_sha256 = Get-FileSha256 $lockPath }
        catch { $problems.Add("the tested revision has no usable externals lock: $($_.Exception.Message)"); $lock = $null }
        if ($lock) {
            foreach ($lib in $lock.libraries) {
                $have = Test-LockedTree (Join-Path $ExternalDir $lib.folder) $lib
                $e = [ordered]@{ version = $lib.version; commit = $lib.commit; url = $lib.url
                                 tree_sha256 = $have.sha256; files = $have.files
                                 lock_tree_sha256 = $lib.tree_sha256; lock_files = [int]$lib.files; matches = $have.matches }
                $externals.libraries[$lib.folder] = $e
                if (-not $have.present) { $problems.Add("external library $($lib.folder) is missing from $ExternalDir") }
                elseif (-not $have.matches) {
                    $problems.Add("external library $($lib.folder) does not match the lock: tree sha256 $($have.sha256) ($($have.files) files), the lock says $($lib.tree_sha256) ($($lib.files) files); fetch a clean copy with tools/setup/fetch_externals.ps1 -Dest <dir>")
                }
            }
        }
        $jc = Join-Path $srcDir 'external\jpegcfg'
        if (Test-Path -LiteralPath $jc) { $j = Get-TreeDigest $jc; $externals.jpegcfg = [ordered]@{ dir = $jc; tree_sha256 = $j.sha256; files = $j.files; source = 'the tested tree' } }
        else { $problems.Add("the tested tree has no external/jpegcfg") }
    }

    # ---------------------------------------------------------------- run --
    $canTest = $problems.Count -eq 0
    if ($canTest) {
        $t = Get-Date
        $configureArgs = @('--preset', $Preset, '-S', $srcDir, '-B', $buildDir, "-DCASTLEMIST_EXTERNAL_DIR=$ExternalDir")
        if (-not $InPlace) { $configureArgs += "-DCASTLEMIST_ARCHIVE_COMMIT=$sha" }
        if (Test-Path -LiteralPath (Join-Path $srcDir 'cmake\Slint.cmake') -PathType Leaf) { $configureArgs += "-DCASTLEMIST_SLINT_SHELL=$SlintShell" }
        $c = Invoke-Logged 'cmake' $configureArgs (Join-Path $OutDir 'configure.log') $srcDir
        $phase['configure'] = [ordered]@{ exit = $c; seconds = [math]::Round(((Get-Date) - $t).TotalSeconds, 1) }
        if ($c -ne 0) { $problems.Add('configure failed (configure.log)'); $canTest = $false }
    }
    if ($canTest) {
        $t = Get-Date
        $c = Invoke-Logged 'cmake' @('--build', $buildDir, '--parallel', "$Jobs") (Join-Path $OutDir 'build.log') $srcDir
        $phase['build'] = [ordered]@{ exit = $c; seconds = [math]::Round(((Get-Date) - $t).TotalSeconds, 1) }
        if ($c -ne 0) { $problems.Add('build failed (build.log)'); $canTest = $false }
    }
    $junit = Join-Path $OutDir 'ctest-junit.xml'
    if ($canTest) {
        $t = Get-Date
        $c = Invoke-Logged 'ctest' @('--test-dir', $buildDir, '--parallel', "$Jobs", '--output-on-failure', '--no-tests=error',
                                     '--output-junit', $junit) (Join-Path $OutDir 'ctest.log') $buildDir
        $phase['test'] = [ordered]@{ exit = $c; seconds = [math]::Round(((Get-Date) - $t).TotalSeconds, 1) }
    }
    if ($InPlace) {
        $after = @(Invoke-Git @('status', '--porcelain', '--untracked-files=normal'))
        $dirtyAfter = $after.Count -gt 0 -and "$after".Trim() -ne ''
        if ("$after" -ne "$dirtyLines") { $reasons.Add('the working tree changed while the gate ran in place') }
    }

    # ------------------------------------------------------------ results --
    if ($canTest) {
        # What CMake resolved: the compiler, flags and options this build actually used.
        $cache = Join-Path $buildDir 'CMakeCache.txt'
        $cmakeResolved = [ordered]@{}
        foreach ($l in (Get-Content -LiteralPath $cache)) {
            if ($l -match '^(CMAKE_(C|CXX|RC)_COMPILER|CMAKE_(C|CXX)_FLAGS(_[A-Z]+)?|CMAKE_(EXE|SHARED)_LINKER_FLAGS|CMAKE_BUILD_TYPE|CMAKE_GENERATOR|CMAKE_MAKE_PROGRAM|CMAKE_AR|CMAKE_LINKER|CMAKE_TOOLCHAIN_FILE|CASTLEMIST_[A-Z0-9_]+)(:[A-Z]+)?=(.*)$') {
                $cmakeResolved[$Matches[1]] = $Matches[8]
            }
        }
        $cc = @(Get-ChildItem -LiteralPath (Join-Path $buildDir 'CMakeFiles') -Recurse -Filter 'CMakeCXXCompiler.cmake' -ErrorAction SilentlyContinue | Select-Object -First 1)
        if ($cc.Count) {
            foreach ($l in (Get-Content -LiteralPath $cc[0].FullName)) {
                if ($l -match '^set\(CMAKE_CXX_COMPILER_(ID|VERSION) "(.*)"\)') { $cmakeResolved["CMAKE_CXX_COMPILER_$($Matches[1])"] = $Matches[2] }
            }
        }

        # Every CTest entry, harness or not (python, cmake -P, Blender, gw2dat_cli).
        $junitStatus = @{}
        if (Test-Path -LiteralPath $junit) {
            [xml]$x = Get-Content -LiteralPath $junit -Raw -Encoding UTF8
            foreach ($tc in @($x.testsuite.testcase)) {
                if (-not $tc) { continue }
                $ok = $tc.status -eq 'run' -and -not $tc.failure
                $st = if ($ok) { 'pass' } else { "$($tc.status)" }
                $ctestTests += [ordered]@{ name = $tc.name; status = $st; seconds = [double]$tc.time }
                $junitStatus[$tc.name] = $st
                if (-not $ok) { $reasons.Add("CTest $($tc.name): $($tc.status)") }
            }
            if ($ctestTests.Count -eq 0) { $reasons.Add('CTest ran no tests') }
        } else {
            $reasons.Add('CTest wrote no JUnit file (ctest.log)')
        }
        # CTest's own verdict too, in case it failed in a way the JUnit file does not show.
        if ($phase['test'].exit -ne 0 -and $reasons.Count -eq 0) { $reasons.Add("ctest exited $($phase['test'].exit) (ctest.log)") }

        $cfgPath = Join-Path $buildDir 'gate_config.json'
        Copy-Item -LiteralPath $cfgPath -Destination (Join-Path $OutDir 'gate_config.json')
        $cfg = Read-Json $cfgPath
        if ($cfg.schema -ne 'castlemist.gate-config/2') { throw [InvalidOperationException]"gate_config.json is $($cfg.schema), not castlemist.gate-config/2" }
        $omitted = @($cfg.omitted)
        $cfgInputs = $cfg.inputs

        # Each harness entry must have written a passing report in this run (its run ID), under its own
        # name, for this gate and with the arguments CMake registered. No report means it crashed or was
        # killed by its CTest timeout; "incomplete" names the case it was in.
        $byTarget = @{}
        foreach ($t in @($cfg.targets)) { $byTarget[$t.target] = @{ exe = $t.exe; exempt = "$($t.exempt)"; entries = @(); runs = @{}; repeats = @{} } }
        foreach ($h in @($cfg.harness)) {
            $file = Join-Path $reportDir ($h.test + '.json')
            $s = [ordered]@{ test = $h.test; target = $h.target; args = @($h.args); repeats = @($h.repeats) }
            if (-not $byTarget.ContainsKey($h.target)) {
                $reasons.Add("$($h.test) runs $($h.target), which gate_config.json does not list as a built test executable")
                $byTarget[$h.target] = @{ exe = $h.exe; exempt = ''; entries = @(); runs = @{}; repeats = @{} }
            }
            $byTarget[$h.target].entries += $h.test
            foreach ($r in @($h.repeats)) { if ($r) { $byTarget[$h.target].repeats[$r] = 1 + [int]$byTarget[$h.target].repeats[$r] } }
            if (-not $junitStatus.ContainsKey($h.test)) { $reasons.Add("$($h.test): not in the CTest results") }
            if (-not (Test-Path -LiteralPath $file -PathType Leaf)) {
                $s.verdict = 'missing'; $reasons.Add("$($h.test): no report (crashed, or killed by its CTest timeout)")
                $suites += $s; continue
            }
            $r = Read-Json $file
            $mismatch = @()
            if ("$($r.run_id)" -ne $runId) { $mismatch += "run_id $($r.run_id)" }
            if ("$($r.test_name)" -ne $h.test) { $mismatch += "test_name $($r.test_name)" }
            if ("$($r.gate)" -ne $Mode) { $mismatch += "gate $($r.gate)" }
            if ((@($r.args) -join "`n") -ne (@($h.args) -join "`n")) { $mismatch += "args [$(@($r.args) -join ' ')]" }
            if ($mismatch.Count) {
                $s.verdict = 'foreign'
                $reasons.Add("$($h.test): its report is not this run's ($($mismatch -join '; ')); expected run $runId, gate $Mode, args [$(@($h.args) -join ' ')]")
                $suites += $s; continue
            }
            $s.verdict = $r.verdict
            $s.counts = $r.counts
            $s.duration_s = [math]::Round($r.duration_ms / 1000.0, 1)
            $s.process_setups = @($r.process_setups)
            $s.skips = @($r.cases | Where-Object { $_.status -eq 'skip' } | ForEach-Object {
                [ordered]@{ case = $_.name; kind = $_.kind; expected = $_.expected; reason = $_.reason } })
            $s.failures = @($r.cases | Where-Object { $_.status -eq 'fail' } | ForEach-Object { [ordered]@{ case = $_.name; message = $_.message } })
            if ($r.verdict -eq 'incomplete') { $reasons.Add("$($h.test): stopped inside $($r.running)") }
            elseif ($r.verdict -ne 'pass') { $reasons.Add("$($h.test): $($r.verdict) ($($r.error))") }
            elseif ($junitStatus[$h.test] -and $junitStatus[$h.test] -ne 'pass') { $reasons.Add("$($h.test): its report says pass, CTest says $($junitStatus[$h.test])") }
            foreach ($c in @($r.cases)) { if ($c) { $byTarget[$h.target].runs[$c.name] = 1 + [int]$byTarget[$h.target].runs[$c.name] } }
            $suites += $s
        }

        # Coverage, from the executables CMake built (not from the reports): each one's --list must
        # succeed, and every listed case must run exactly once across its entries, plus once more
        # for each entry that declares it as a repeat. An executable no entry runs fails.
        foreach ($tn in ($byTarget.Keys | Sort-Object)) {
            $b = $byTarget[$tn]
            $cv = [ordered]@{ target = $tn; entries = @($b.entries) }
            if ($b.exempt) {
                $cv.exempt = $b.exempt
                if ($b.entries.Count) { $reasons.Add("$tn is exempt from coverage ($($b.exempt)) but harness entries run it: $($b.entries -join ', ')") }
                $coverage += $cv; continue
            }
            if ($b.entries.Count -eq 0) { $reasons.Add("$tn is built but no CTest harness entry runs it") }
            $listLog = Join-Path $OutDir ("list-$tn.txt")
            $lc = Invoke-Logged $b.exe @('--list') $listLog $buildDir
            $all = @(Get-Content -LiteralPath $listLog | Where-Object { $_ })
            $cv.list_exit = $lc
            if ($lc -ne 0) { $reasons.Add("$tn --list exited $lc ($([IO.Path]::GetFileName($listLog)))") }
            if ($all.Count -eq 0) { $reasons.Add("$tn --list printed no cases") }
            $listed = @{}
            foreach ($n in $all) { $listed[$n] = 1 + [int]$listed[$n] }
            $dups = @($listed.Keys | Where-Object { $listed[$_] -gt 1 })
            if ($dups.Count) { $reasons.Add("$tn lists $($dups.Count) case name(s) twice: $($dups[0..([math]::Min(4, $dups.Count - 1))] -join ', ')") }
            $notRun = @(); $extra = @(); $short_ = @(); $unknown = @()
            foreach ($n in $listed.Keys) {
                $want = 1 + [int]$b.repeats[$n]
                $got = [int]$b.runs[$n]
                if ($got -eq 0) { $notRun += $n }
                elseif ($got -gt $want) { $extra += "$n ($got runs, $want expected)" }
                elseif ($got -lt $want) { $short_ += "$n ($got runs, $want expected)" }
            }
            foreach ($n in $b.runs.Keys) { if (-not $listed.ContainsKey($n)) { $unknown += $n } }
            foreach ($n in $b.repeats.Keys) { if (-not $listed.ContainsKey($n)) { $unknown += "$n (declared repeat)" } }
            $runsTotal = 0; foreach ($v in $b.runs.Values) { $runsTotal += $v }
            $repTotal = 0; foreach ($v in $b.repeats.Values) { $repTotal += $v }
            $cv.cases = $listed.Count; $cv.unique_run = @($b.runs.Keys | Where-Object { $listed.ContainsKey($_) }).Count
            $cv.case_runs = $runsTotal; $cv.declared_repeats = $repTotal
            $cv.not_run = @($notRun | Sort-Object); $cv.unexpected_repeats = @($extra | Sort-Object)
            $cv.missing_repeats = @($short_ | Sort-Object); $cv.unlisted = @($unknown | Sort-Object)
            if ($notRun.Count) { $reasons.Add("$tn has $($notRun.Count) case(s) no CTest entry runs: $(@($notRun | Sort-Object)[0..([math]::Min(4, $notRun.Count - 1))] -join ', ')") }
            if ($extra.Count) { $reasons.Add("$tn runs $($extra.Count) case(s) more often than declared (an overlap between its entries): $(@($extra | Sort-Object)[0..([math]::Min(4, $extra.Count - 1))] -join ', ')") }
            if ($short_.Count) { $reasons.Add("$tn runs $($short_.Count) declared repeat(s) fewer times than declared: $($short_ -join ', ')") }
            if ($unknown.Count) { $reasons.Add("$tn ran or declared case(s) its --list does not print: $($unknown -join ', ')") }
            $totals.unique_cases += $cv.unique_run
            $totals.declared_repeats += $repTotal
            $coverage += $cv
        }
    }
}
catch {
    $where = if ($_.InvocationInfo) { " (run_gate.ps1 line $($_.InvocationInfo.ScriptLineNumber))" } else { '' }
    $problems.Add("runner error: $($_.Exception.Message)$where")
}

# ------------------------------------------------------------ finalization --
# The one path every run ends on.

$verdict = 'pass'
foreach ($p in $problems) { $reasons.Insert(0, $p) }
if ($problems.Count) { $verdict = 'error' } elseif ($reasons.Count) { $verdict = 'fail' }
$kind = if ($InPlace) { 'diagnostic' } else { 'verdict' }

$totals.ctest_entries = $ctestTests.Count
$totals.ctest_passed = @($ctestTests | Where-Object { $_.status -eq 'pass' }).Count
foreach ($s in $suites) {
    if ($s.counts) {
        $totals.cases += $s.counts.run; $totals.passed += $s.counts.passed; $totals.failed += $s.counts.failed
        $totals.skipped += $s.counts.skipped; $totals.skipped_unexpected += $s.counts.skipped_unexpected
    }
}

$gateName = if ($Mode -eq 'datafree') { 'Data-free' } else { 'Real Data' }
if (-not $claimed) {
    # The output folder is not this run's (it existed, or another run claimed it): write nothing there.
    Write-Host "$gateName gate at $short : ERROR (no report written)"
    foreach ($r in $reasons) { Write-Host "  - $r" }
    exit 2
}

# After a pass: remove only what this run made (its TMP child and, with -CleanOnPass, its source and build).
$cleanup = [ordered]@{}
if ($verdict -eq 'pass') {
    try { if ($temp.dir) { $temp.cleanup = Remove-OwnedDir $temp.dir '.cm-gate-owner' } } catch { $temp.cleanup = "failed: $($_.Exception.Message)" }
    if ($CleanOnPass) {
        try {
            if ($buildDir -and (Test-Path -LiteralPath $buildDir)) {
                # build/ is made by this run inside the claimed OutDir; its marker is OutDir's own.
                if ((Get-Content -LiteralPath (Join-Path $OutDir '.gate-run') -Raw).Trim() -eq $runId) { Remove-Item -LiteralPath $buildDir -Recurse -Force; $cleanup.build = 'removed' }
                else { $cleanup.build = 'kept: OutDir is not this run''s' }
            }
        } catch { $cleanup.build = "failed: $($_.Exception.Message)" }
        try { if (-not $InPlace -and $srcDir) { $cleanup.src = Remove-OwnedDir $srcDir '.gate-run' } } catch { $cleanup.src = "failed: $($_.Exception.Message)" }
    }
} else {
    $temp.cleanup = 'kept for inspection (the gate did not pass)'
}

$report = [ordered]@{
    schema = 'castlemist.gate-report/2'
    gate = $gateName
    mode = $Mode
    kind = $kind
    certifies_sha = ($kind -eq 'verdict')
    verdict = $verdict
    reasons = @($reasons)
    run_id = $runId
    sha = $sha
    subject = $subject
    branch = $branch
    checkout_head = $headSha
    checkout_dirty = $dirty
    checkout_dirty_after = $dirtyAfter
    tested_tree = $(if ($InPlace) { "working tree at $Repo (diagnostic: ignored files and edits made during the run are not part of the SHA)" } else { "git archive of $sha" })
    in_place_inputs = $inPlaceInputs
    runner = $runner
    started_utc = $started.ToString('yyyy-MM-ddTHH:mm:ssZ')
    finished_utc = (Get-Date).ToUniversalTime().ToString('yyyy-MM-ddTHH:mm:ssZ')
    preset = $Preset
    slint_shell = $SlintShell
    out_dir = $OutDir
    temp = $temp
    cleanup = $cleanup
    toolchain = $toolchain
    msys2 = $msys2
    cmake_resolved = $cmakeResolved
    configured_inputs = $cfgInputs
    externals = $externals
    real_data_inputs = $realInputs
    expected_skip_kinds = @($(if ($Mode -eq 'datafree') { @('data', 'opt-in') } else { @('opt-in') }) + $allowedExtra)
    phases = $phase
    totals = $totals
    omitted_at_configure = $omitted
    suites = $suites
    coverage = $coverage
    ctest = $ctestTests
}
$jsonPath = Join-Path $OutDir 'gate-report.json'
Write-Utf8 $jsonPath ($report | ConvertTo-Json -Depth 12)

# ---------------------------------------------------------------- markdown --

$md = New-Object System.Text.StringBuilder
function L([string]$s = '') { [void]$md.AppendLine($s) }
$title = if ($kind -eq 'diagnostic') { "$($verdict.ToUpper()) (DIAGNOSTIC: in place, certifies no SHA)" } else { $verdict.ToUpper() }
L "# $gateName gate: $title"
L
L "| | |"
L "|---|---|"
L "| SHA | ``$sha`` ($subject) |"
L "| Run | ``$runId`` |"
L "| Checkout | $branch at ``$(if ($headSha) { $headSha.Substring(0, 10) })``, dirty: $dirty |"
L "| Tested | $($report.tested_tree) |"
L "| Runner | ``$($runner.git_blob)``; the tested revision's: $(if ($runner.matches_tested_rev) { 'yes' } else { "**no** (tested revision has ``$($runner.tested_rev_git_blob)``)" }) |"
L "| When (UTC) | $($report.started_utc) to $($report.finished_utc) |"
L "| Toolchain | $($toolchain.gcc.version); $($toolchain.cmake.version); ninja $($toolchain.ninja.version) |"
L "| MSYS2 | $(if ($msys2.packages) { "$($msys2.packages) packages (msys2-packages.txt, sha256 $($msys2.list_sha256.Substring(0, 16)))" } else { $msys2.pacman }) |"
L "| Compiler (CMake) | $(if ($cmakeResolved) { "$($cmakeResolved.CMAKE_CXX_COMPILER) $($cmakeResolved.CMAKE_CXX_COMPILER_ID) $($cmakeResolved.CMAKE_CXX_COMPILER_VERSION), $($cmakeResolved.CMAKE_BUILD_TYPE)" }) |"
L "| Rust / Slint | $($toolchain.rustc.version); $($toolchain.cargo.version); x86_64-pc-windows-gnu $($toolchain.rust_gnu_target); Slint $($toolchain.slint) |"
L "| Python / Blender | $($toolchain.python.version) / $(if ($cfgInputs -and $cfgInputs.blender) { $cfgInputs.blender } else { 'not used' }) |"
L "| Externals | ``$ExternalDir`` |"
L "| TMP | ``$($temp.dir)`` ($($temp.cleanup)) |"
L "| Accepted skips | $($report.expected_skip_kinds -join ', ') |"
L "| Totals | CTest $($totals.ctest_passed)/$($totals.ctest_entries) passed; harness case runs $($totals.passed) passed, $($totals.failed) failed, $($totals.skipped) skipped ($($totals.skipped_unexpected) unexpected); $($totals.unique_cases) unique cases, of which $($totals.declared_repeats) run a second time by declaration |"
L
if ($reasons.Count) { L '## Why it did not pass'; L; foreach ($r in $reasons) { L "- $r" }; L }
if ($Mode -eq 'realdata') {
    L '## Real-data inputs'; L
    foreach ($k in $realInputs.Keys) {
        $i = $realInputs[$k]
        $what = if (-not $i.exists) {
            if ($i.optional) { 'not set (optional)' } else { 'missing' }
        } elseif ($i.Contains('files')) {
            "folder, $($i.files) files"
        } else {
            "$($i.bytes) bytes, modified $($i.modified_utc), sha256 $($i.sha256)"
        }
        L "- $k ``$($i.path)``: $what"
    }
    L
}
L '## Suites'; L
L '| CTest entry | verdict | passed | failed | skipped | unexpected | seconds |'
L '|---|---|---|---|---|---|---|'
foreach ($s in $suites) {
    if ($s.counts) { L "| $($s.test) | $($s.verdict) | $($s.counts.passed) | $($s.counts.failed) | $($s.counts.skipped) | $($s.counts.skipped_unexpected) | $($s.duration_s) |" }
    else { L "| $($s.test) | $($s.verdict) | | | | | |" }
}
$other = @($ctestTests | Where-Object { $n = $_.name; -not ($suites | Where-Object { $_.test -eq $n }) })
L
L "Other CTest entries (Python, CMake scripts, Blender, CLI, gate self-tests): $(@($other | Where-Object { $_.status -eq 'pass' }).Count)/$($other.Count) passed."
$bad = @($other | Where-Object { $_.status -ne 'pass' })
foreach ($b in $bad) { L "- $($b.name): $($b.status)" }
L
L '## Skip reasons'; L
$skipRows = @{}
foreach ($s in $suites) { foreach ($k in $s.skips) {
    $key = "$($s.test)|$($k.kind)|$($k.expected)|$($k.reason)"
    if ($skipRows.ContainsKey($key)) { $skipRows[$key]++ } else { $skipRows[$key] = 1 } } }
if ($skipRows.Count) {
    L '| CTest entry | kind | expected | count | reason |'
    L '|---|---|---|---|---|'
    foreach ($key in ($skipRows.Keys | Sort-Object)) { $p = $key.Split('|', 4); L "| $($p[0]) | $($p[1]) | $($p[2]) | $($skipRows[$key]) | $($p[3]) |" }
} else { L 'None.' }
L
L '## Coverage'; L
L '| executable | entries | cases | unique run | case runs | declared repeats | not run / overlaps |'
L '|---|---|---|---|---|---|---|'
foreach ($c in $coverage) {
    if ($c.exempt) { L "| $($c.target) | $(@($c.entries).Count) | exempt: $($c.exempt) | | | | |"; continue }
    $issues = @($c.not_run).Count + @($c.unexpected_repeats).Count + @($c.missing_repeats).Count + @($c.unlisted).Count
    L "| $($c.target) | $(@($c.entries).Count) | $($c.cases) | $($c.unique_run) | $($c.case_runs) | $($c.declared_repeats) | $issues |"
}
L
L '## External dependencies'; L
L "Checked against ``$($externals.lock_file)``."
L
L '| library | version | tree SHA-256 (first 16) | files | matches the lock |'
L '|---|---|---|---|---|'
if ($externals.libraries) {
    foreach ($n in $externals.libraries.Keys) {
        $e = $externals.libraries[$n]
        L "| $n | $($e.version) | $(if ($e.tree_sha256) { $e.tree_sha256.Substring(0, 16) } else { 'missing' }) | $($e.files) | $(if ($e.matches) { 'yes' } else { '**no**' }) |"
    }
}
if ($externals.jpegcfg) { L "| jpegcfg | tested tree | $($externals.jpegcfg.tree_sha256.Substring(0, 16)) | $($externals.jpegcfg.files) | (tracked) |" }
L
L '## Omitted at configure time'; L
if ($omitted.Count) { foreach ($o in $omitted) { L "- $($o.what): $($o.reason)" } } else { L 'None.' }
L
L "Logs and per-suite reports: ``$OutDir``$(if ($cleanup.build -eq 'removed') { ' (source export and build tree removed after the pass, -CleanOnPass)' })"
$mdPath = Join-Path $OutDir 'gate-report.md'
Write-Utf8 $mdPath $md.ToString()

Write-Host "$gateName gate at $short : $title"
foreach ($r in $reasons) { Write-Host "  - $r" }
Write-Host "  $jsonPath"
Write-Host "  $mdPath"
if ($verdict -eq 'pass') { exit 0 } elseif ($verdict -eq 'fail') { exit 1 } else { exit 2 }
