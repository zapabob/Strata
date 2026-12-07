#Requires -Version 5.1
<#
Build a patch in a fresh, detached worktree. The default is a local review build.
This script never pulls, commits, tags, pushes, or creates a release.
See tests/hyper_photon/deploy_README.md for configuration and install examples.
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)][string]$RepoDir,
    [Parameter(Mandatory = $true)][string]$PatchFile,
    [Parameter(Mandatory = $true)][ValidateNotNullOrEmpty()][string[]]$ConfigureArguments,
    [string]$BaseRef = 'HEAD',
    [string]$SourceSubdir = 'engine',
    [string]$RunDir,
    [string]$BuildDir,
    [string]$BuildTarget = 'strata',
    [string]$Configuration = 'Release',
    [string]$BuiltExeRelativePath = 'strata.exe',
    [switch]$Install,
    [string]$InstallTarget,
    [string]$ManifestFile,
    [string]$ManifestSha256Pointer,
    [string]$ManifestSizePointer,
    # Compatibility only: publishing is disabled whether this flag is present or absent.
    [switch]$SkipPush
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

function Invoke-NativeChecked {
    param([string]$Program, [string[]]$Arguments)
    # Windows PowerShell 5.1 does not throw for a native nonzero exit code.
    # Do not infer success from stdout, $?, or the existence of an old executable.
    $global:LASTEXITCODE = 0
    $output = @(& $Program @Arguments)
    $nativeExit = $LASTEXITCODE
    if ($nativeExit -ne 0) {
        foreach ($line in $output) { Write-Host $line }
        throw "$Program failed with exit code $nativeExit. Arguments: $($Arguments -join ' ')"
    }
    return $output
}

function Get-FullPath {
    param([string]$Path)
    if ([string]::IsNullOrWhiteSpace($Path)) { throw 'An empty path is not allowed.' }
    if (-not [IO.Path]::IsPathRooted($Path)) { $Path = Join-Path $PWD.ProviderPath $Path }
    $full = [IO.Path]::GetFullPath($Path)
    if ($full.Length -gt [IO.Path]::GetPathRoot($full).Length) { return $full.TrimEnd([char[]]@('\', '/')) }
    return $full
}

function Test-SamePath {
    param([string]$Left, [string]$Right)
    return [string]::Equals((Get-FullPath $Left), (Get-FullPath $Right), [StringComparison]::OrdinalIgnoreCase)
}

function Test-InDirectory {
    param([string]$Path, [string]$Directory)
    $prefix = (Get-FullPath $Directory).TrimEnd([char[]]@('\', '/')) + [IO.Path]::DirectorySeparatorChar
    return (Get-FullPath $Path).StartsWith($prefix, [StringComparison]::OrdinalIgnoreCase)
}

function Get-ContainedPath {
    param([string]$Directory, [string]$RelativePath)
    if ([IO.Path]::IsPathRooted($RelativePath)) { throw "Expected a relative path: $RelativePath" }
    $result = Get-FullPath (Join-Path $Directory $RelativePath)
    if (-not (Test-SamePath $result $Directory) -and -not (Test-InDirectory $result $Directory)) {
        throw "Path escapes its directory: $RelativePath"
    }
    return $result
}

function Assert-ConfigureArguments {
    param([string[]]$Items)
    # Accept configuration inputs only. In particular, -S/-B, positional source
    # paths, presets, --build, --install and -P cannot redirect this invocation.
    $takesValue = @('-G', '-A', '-T', '-D', '-U', '-C', '--toolchain', '--install-prefix')
    $flags = @('-Wdev', '-Wno-dev', '-Werror=dev', '-Wno-error=dev',
               '-Wdeprecated', '-Wno-deprecated', '-Werror=deprecated', '-Wno-error=deprecated',
               '--warn-uninitialized', '--no-warn-unused-cli')
    for ($i = 0; $i -lt $Items.Count; ++$i) {
        $item = $Items[$i]
        if ($takesValue -contains $item) {
            ++$i
            if ($i -ge $Items.Count -or [string]::IsNullOrWhiteSpace($Items[$i]) -or $Items[$i].StartsWith('-')) {
                throw "Missing configuration value after $item."
            }
        } elseif ($item -match '^-[DUC].+' -or $item -match '^--(toolchain|install-prefix)=.+' -or $flags -contains $item) {
            continue
        } else {
            throw "Unsupported CMake configuration argument: $item. Supply the reviewed -G/-A/-T/-D/-C settings explicitly."
        }
    }
}

function Assert-CacheSource {
    param([string]$Directory, [string]$ExpectedSource)
    $cachePath = Join-Path $Directory 'CMakeCache.txt'
    if (-not (Test-Path -LiteralPath $cachePath -PathType Leaf)) { throw "CMake did not create $cachePath." }
    $cache = [IO.File]::ReadAllLines($cachePath)
    foreach ($binding in @(@('CMAKE_HOME_DIRECTORY', $ExpectedSource), @('CMAKE_CACHEFILE_DIR', $Directory))) {
        $matches = @($cache | Where-Object { $_ -match ('^' + $binding[0] + ':INTERNAL=') })
        if ($matches.Count -ne 1) { throw "Missing or ambiguous $($binding[0]) in $cachePath." }
        $actual = $matches[0].Substring($matches[0].IndexOf('=') + 1)
        if (-not (Test-SamePath $actual $binding[1])) {
            throw "CMake cache points outside this run: $($binding[0])=$actual; expected $($binding[1])."
        }
    }
}

function Get-JsonLeaf {
    param($Document, [string]$Pointer)
    # RFC 6901 object/array lookup; require an existing leaf, never guess a schema.
    if (-not $Pointer.StartsWith('/') -or $Pointer -match '~(?![01])') { throw "Invalid JSON pointer: $Pointer" }
    $tokens = $Pointer.Substring(1).Split('/')
    $current = $Document
    for ($i = 0; $i -lt $tokens.Count; ++$i) {
        $token = $tokens[$i].Replace('~1', '/').Replace('~0', '~')
        if ($null -eq $current) { throw "Missing manifest field: $Pointer" }
        $isArray = $current -is [Array]
        if ($isArray) {
            if ($token -notmatch '^(0|[1-9][0-9]*)$' -or [long]$token -ge $current.Length) {
                throw "Invalid manifest array index in $Pointer."
            }
            $key = [int]$token
            $value = $current[$key]
        } else {
            $property = $current.PSObject.Properties[$token]
            if ($null -eq $property) { throw "Missing manifest field: $Pointer" }
            $key = $token
            $value = $property.Value
        }
        if ($i -eq $tokens.Count - 1) {
            return [pscustomobject]@{ Parent = $current; Key = $key; IsArray = $isArray; Value = $value }
        }
        $current = $value
    }
}

function Set-JsonLeaf {
    param($Leaf, $Value)
    if ($Leaf.IsArray) { $Leaf.Parent[$Leaf.Key] = $Value }
    else { $Leaf.Parent.PSObject.Properties[$Leaf.Key].Value = $Value }
}

function Get-Sha256 {
    param([string]$Path)
    return (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash.ToLowerInvariant()
}

function Install-VerifiedBinary {
    param([string]$Binary, [string]$Target, [string]$Manifest,
          [string]$HashPointer, [string]$SizePointer, [string]$RunId)
    if (-not (Test-Path -LiteralPath $Target -PathType Leaf) -or -not (Test-Path -LiteralPath $Manifest -PathType Leaf)) {
        throw 'Install requires an existing, explicitly named executable and manifest.'
    }
    if (Test-SamePath $Target $Manifest) { throw 'Executable and manifest paths must be different.' }
    if ($HashPointer -eq $SizePointer) { throw 'Manifest hash and size pointers must be different.' }
    $oldHash = Get-Sha256 $Target
    $oldSize = (Get-Item -LiteralPath $Target).Length
    $oldManifestHash = Get-Sha256 $Manifest
    $document = [IO.File]::ReadAllText($Manifest) | ConvertFrom-Json
    $hashLeaf = Get-JsonLeaf $document $HashPointer
    $sizeLeaf = Get-JsonLeaf $document $SizePointer
    if ($hashLeaf.Value -isnot [string] -or $hashLeaf.Value -notmatch '^[0-9a-fA-F]{64}$' -or
        $hashLeaf.Value.ToLowerInvariant() -ne $oldHash -or
        $sizeLeaf.Value -is [string] -or $null -eq $sizeLeaf.Value -or [decimal]$sizeLeaf.Value -ne [decimal]$oldSize) {
        throw 'Selected manifest fields do not describe the existing target binary. No files were installed.'
    }
    $newHash = Get-Sha256 $Binary
    $newSize = (Get-Item -LiteralPath $Binary).Length
    Set-JsonLeaf $hashLeaf $newHash
    Set-JsonLeaf $sizeLeaf $newSize
    $stagedExe = "$Target.$RunId.staged"
    $stagedManifest = "$Manifest.$RunId.staged"
    $exeBackup = "$Target.$RunId.bak"
    $manifestBackup = "$Manifest.$RunId.bak"
    foreach ($path in @($stagedExe, $stagedManifest, $exeBackup, $manifestBackup)) {
        if (Test-Path -LiteralPath $path) { throw "Refusing to overwrite recovery/staging file: $path" }
    }
    $exeReplaced = $false
    $manifestReplaced = $false
    try {
        [IO.File]::Copy($Binary, $stagedExe, $false)
        [IO.File]::WriteAllText($stagedManifest, ($document | ConvertTo-Json -Depth 100), [Text.UTF8Encoding]::new($false))
        $checkDocument = [IO.File]::ReadAllText($stagedManifest) | ConvertFrom-Json
        if ((Get-Sha256 $stagedExe) -ne $newHash -or
            (Get-JsonLeaf $checkDocument $HashPointer).Value -ne $newHash -or
            (Get-JsonLeaf $checkDocument $SizePointer).Value -ne $newSize) { throw 'Staged install verification failed.' }
        # Refuse a target changed concurrently while the manifest was prepared.
        if ((Get-Sha256 $Target) -ne $oldHash -or (Get-Sha256 $Manifest) -ne $oldManifestHash) {
            throw 'Install target or manifest changed during preparation.'
        }
        [IO.File]::Copy($Target, $exeBackup, $false)
        [IO.File]::Copy($Manifest, $manifestBackup, $false)
        # File.Replace requires the destination to exist and replaces each file
        # atomically. The pair is not atomic; an error rolls both back below.
        [IO.File]::Replace($stagedExe, $Target, [NullString]::Value)
        $exeReplaced = $true
        [IO.File]::Replace($stagedManifest, $Manifest, [NullString]::Value)
        $manifestReplaced = $true
        if ((Get-Sha256 $Target) -ne $newHash) { throw 'Installed binary hash mismatch.' }
        $installed = [IO.File]::ReadAllText($Manifest) | ConvertFrom-Json
        if ((Get-JsonLeaf $installed $HashPointer).Value -ne $newHash -or
            (Get-JsonLeaf $installed $SizePointer).Value -ne (Get-Item -LiteralPath $Target).Length) {
            throw 'Installed manifest verification failed.'
        }
    } catch {
        $failure = $_.Exception.Message
        $rollbackErrors = @()
        if ($manifestReplaced) {
            try { [IO.File]::Copy($manifestBackup, $Manifest, $true) } catch { $rollbackErrors += $_.Exception.Message }
        }
        if ($exeReplaced) {
            try { [IO.File]::Copy($exeBackup, $Target, $true) } catch { $rollbackErrors += $_.Exception.Message }
        }
        throw "Install failed: $failure. Rollback errors: $($rollbackErrors -join '; '). Backups: $exeBackup ; $manifestBackup"
    } finally {
        foreach ($path in @($stagedExe, $stagedManifest)) {
            if (Test-Path -LiteralPath $path) { Remove-Item -LiteralPath $path -ErrorAction SilentlyContinue }
        }
    }
    return [pscustomobject]@{ Target = $Target; Manifest = $Manifest; BinaryBackup = $exeBackup; ManifestBackup = $manifestBackup }
}

Assert-ConfigureArguments $ConfigureArguments
if ($BaseRef.StartsWith('-')) { throw 'BaseRef must name a local revision, not an option.' }
if ($BuildTarget.StartsWith('-') -or [string]::IsNullOrWhiteSpace($BuildTarget)) { throw 'Invalid build target.' }
if ($SkipPush) { Write-Warning '-SkipPush is retained for compatibility. This script never publishes, with or without it.' }
if ($Install) {
    foreach ($required in @($InstallTarget, $ManifestFile, $ManifestSha256Pointer, $ManifestSizePointer)) {
        if ([string]::IsNullOrWhiteSpace($required)) {
            throw '-Install requires -InstallTarget, -ManifestFile, -ManifestSha256Pointer and -ManifestSizePointer.'
        }
    }
} elseif ($InstallTarget -or $ManifestFile -or $ManifestSha256Pointer -or $ManifestSizePointer) {
    throw 'Install parameters require the explicit -Install switch.'
}

$RepoDir = Get-FullPath (Resolve-Path -LiteralPath $RepoDir).Path
$PatchFile = Get-FullPath (Resolve-Path -LiteralPath $PatchFile).Path
if (-not (Test-Path -LiteralPath $PatchFile -PathType Leaf)) { throw 'PatchFile must be a file.' }
$gitRoot = (Invoke-NativeChecked 'git' @('-C', $RepoDir, 'rev-parse', '--show-toplevel') | Out-String).Trim()
if (-not (Test-SamePath $gitRoot $RepoDir)) { throw 'RepoDir must be the Git worktree root.' }
$dirty = @(Invoke-NativeChecked 'git' @('-C', $RepoDir, 'status', '--porcelain', '--untracked-files=all'))
if ($dirty.Count -ne 0) { throw 'RepoDir has local changes. Use a clean checkout and keep the input patch outside it.' }
$baseCommit = (Invoke-NativeChecked 'git' @('-C', $RepoDir, 'rev-parse', '--verify', "${BaseRef}^{commit}") | Out-String).Trim()
if ($baseCommit -notmatch '^([0-9a-fA-F]{40}|[0-9a-fA-F]{64})$') { throw 'Could not resolve an unambiguous base commit.' }
$runId = (Get-Date).ToUniversalTime().ToString('yyyyMMddTHHmmssZ') + '-' + [guid]::NewGuid().ToString('N')
if ([string]::IsNullOrWhiteSpace($RunDir)) { $RunDir = Join-Path (Split-Path $RepoDir -Parent) "strata-review-$runId" }
$RunDir = Get-FullPath $RunDir
if ((Test-Path -LiteralPath $RunDir) -or (Test-SamePath $RunDir $RepoDir) -or (Test-InDirectory $RunDir $RepoDir)) {
    throw 'RunDir must be a new directory outside RepoDir.'
}
$worktree = Join-Path $RunDir 'source'
if ([string]::IsNullOrWhiteSpace($BuildDir)) { $BuildDir = Join-Path $RunDir 'build' }
$BuildDir = Get-FullPath $BuildDir
if ((Test-Path -LiteralPath $BuildDir) -or (Test-SamePath $BuildDir $RepoDir) -or
    (Test-InDirectory $BuildDir $RepoDir) -or (Test-SamePath $BuildDir $worktree) -or
    (Test-InDirectory $BuildDir $worktree) -or (Test-SamePath $BuildDir $RunDir) -or
    (Test-InDirectory $RunDir $BuildDir)) {
    throw 'BuildDir must be new and separate from source directories. Existing build directories and executables are refused.'
}
$source = Get-ContainedPath $worktree $SourceSubdir
$builtExe = Get-ContainedPath $BuildDir $BuiltExeRelativePath
if ([IO.Path]::GetExtension($builtExe) -ine '.exe') { throw 'BuiltExeRelativePath must name the expected executable.' }
if ($Install) {
    $InstallTarget = Get-FullPath $InstallTarget
    $ManifestFile = Get-FullPath $ManifestFile
    foreach ($path in @($InstallTarget, $ManifestFile)) {
        if ((Test-InDirectory $path $RunDir) -or (Test-InDirectory $path $RepoDir) -or (Test-InDirectory $path $BuildDir)) {
            throw 'Install destinations must be separate from the repository and review build.'
        }
    }
}

New-Item -ItemType Directory -Path $RunDir | Out-Null
$patchSnapshot = Join-Path $RunDir 'input.patch'
[IO.File]::Copy($PatchFile, $patchSnapshot, $false)
$reportPath = Join-Path $RunDir 'review-report.json'
$report = [ordered]@{
    Status = 'preparing'; BaseCommit = $baseCommit; PatchFile = $PatchFile; PatchSnapshot = $patchSnapshot
    PatchSha256 = (Get-Sha256 $patchSnapshot)
    Worktree = $worktree; Source = $source; BuildDir = $BuildDir; ConfigureArguments = $ConfigureArguments
    BuildTarget = $BuildTarget; Configuration = $Configuration; Binary = $builtExe; Published = $false
}
try {
    Write-Host 'Creating an isolated review worktree.' -ForegroundColor Cyan
    Invoke-NativeChecked 'git' @('-C', $RepoDir, 'worktree', 'add', '--detach', $worktree, $baseCommit) | ForEach-Object { Write-Host $_ }
    # --index confines staging to the patch. The caller's checkout/index is untouched.
    Invoke-NativeChecked 'git' @('-C', $worktree, 'apply', '--check', '--index', '--', $patchSnapshot) | ForEach-Object { Write-Host $_ }
    Invoke-NativeChecked 'git' @('-C', $worktree, 'apply', '--index', '--', $patchSnapshot) | ForEach-Object { Write-Host $_ }
    if (-not (Test-Path -LiteralPath (Join-Path $source 'CMakeLists.txt') -PathType Leaf)) {
        throw "No CMakeLists.txt under $source. This patch package is not a complete buildable repository."
    }
    $report['PatchSummary'] = @(Invoke-NativeChecked 'git' @('-C', $worktree, 'diff', '--cached', '--stat'))
    Write-Host 'Configuring a new build with the caller-supplied settings.' -ForegroundColor Cyan
    $configure = @('-S', $source, '-B', $BuildDir) + $ConfigureArguments
    Invoke-NativeChecked 'cmake' $configure | ForEach-Object { Write-Host $_ }
    Assert-CacheSource $BuildDir $source
    if (Test-Path -LiteralPath $builtExe) { throw "Executable exists before the build; refusing stale output: $builtExe" }
    Write-Host 'Building the review executable.' -ForegroundColor Cyan
    $buildArguments = @('--build', $BuildDir, '--target', $BuildTarget, '--config', $Configuration)
    Invoke-NativeChecked 'cmake' $buildArguments | ForEach-Object { Write-Host $_ }
    Assert-CacheSource $BuildDir $source
    if (-not (Test-Path -LiteralPath $builtExe -PathType Leaf) -or (Get-Item -LiteralPath $builtExe).Length -eq 0) {
        throw "Successful build did not produce a nonempty expected executable: $builtExe"
    }
    $report['BinarySha256'] = Get-Sha256 $builtExe
    $report['BinaryBytes'] = (Get-Item -LiteralPath $builtExe).Length
    $report['Status'] = 'built-for-review'
    if ($Install) {
        $report['Installation'] = Install-VerifiedBinary $builtExe $InstallTarget $ManifestFile $ManifestSha256Pointer $ManifestSizePointer $runId
        $report['Status'] = 'built-and-installed'
    }
} catch {
    $report['Status'] = 'failed'
    $report['Error'] = $_.Exception.Message
    throw
} finally {
    [IO.File]::WriteAllText($reportPath, ($report | ConvertTo-Json -Depth 20), [Text.UTF8Encoding]::new($false))
    Write-Host "Review worktree retained: $worktree"
    Write-Host "Review report: $reportPath"
}
Write-Host "Completed: $($report['Status']). No commit, push, tag, or release was created." -ForegroundColor Green
[pscustomobject]$report
