#Requires -Version 5.1
<#
Standalone Windows PowerShell regression harness. No Pester installation is
needed. git and cmake are in-process command doubles; no real repository,
compiler, installed component, network, or remote release is used.
Run in a fresh powershell.exe -NoProfile process; see deploy_README.md.
#>
[CmdletBinding()]
param([string]$DeploymentScript = '')
if ([string]::IsNullOrWhiteSpace($DeploymentScript)) { $DeploymentScript = Join-Path $PSScriptRoot '..\..\deploy_strata_v01110.ps1' }

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$DeploymentScript = (Resolve-Path -LiteralPath $DeploymentScript).Path
$originalGit = Get-Item Function:\git -ErrorAction SilentlyContinue
$originalCMake = Get-Item Function:\cmake -ErrorAction SilentlyContinue
$testRoot = Join-Path ([IO.Path]::GetTempPath()) ('strata-deploy-tests-' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $testRoot | Out-Null
$passed = 0

function Assert-True {
    param([bool]$Condition, [string]$Message)
    if (-not $Condition) { throw "Assertion failed: $Message" }
}

function global:git {
    $items = @($args)
    $global:StrataDeployTest.Commands.Add([pscustomobject]@{ Program = 'git'; Items = $items })
    $global:LASTEXITCODE = 0
    $verb = $items[2]
    switch ($verb) {
        'rev-parse' {
            if ($items[3] -eq '--show-toplevel') { return $global:StrataDeployTest.Repo }
            if ($global:StrataDeployTest.Failure -eq 'resolve') { $global:LASTEXITCODE = 41; return }
            return ('a' * 40)
        }
        'status' {
            if ($global:StrataDeployTest.Failure -eq 'dirty') { return ' M tracked.cpp' }
            return
        }
        'worktree' {
            if ($global:StrataDeployTest.Failure -eq 'worktree') { $global:LASTEXITCODE = 42; return }
            $source = $items[5]
            New-Item -ItemType Directory -Path (Join-Path $source 'engine') | Out-Null
            if ($global:StrataDeployTest.Failure -ne 'missing-cmakelists') {
                [IO.File]::WriteAllText((Join-Path $source 'engine\CMakeLists.txt'), '# test fixture only')
            }
            return
        }
        'apply' {
            if ($items -contains '--check') {
                if ($global:StrataDeployTest.Failure -eq 'preflight') { $global:LASTEXITCODE = 43 }
            } elseif ($global:StrataDeployTest.Failure -eq 'apply') { $global:LASTEXITCODE = 44 }
            return
        }
        'diff' { return ' engine/test.cpp | 1 +' }
        default { throw "Unexpected git command: $($items -join ' ')" }
    }
}

function global:cmake {
    $items = @($args)
    $global:StrataDeployTest.Commands.Add([pscustomobject]@{ Program = 'cmake'; Items = $items })
    $global:LASTEXITCODE = 0
    if ($items[0] -eq '-S') {
        $source = $items[1]
        $build = $items[3]
        New-Item -ItemType Directory -Path $build | Out-Null
        if ($global:StrataDeployTest.Failure -eq 'wrong-cache-source') { $source = $global:StrataDeployTest.Repo }
        $cache = "CMAKE_HOME_DIRECTORY:INTERNAL=$source`nCMAKE_CACHEFILE_DIR:INTERNAL=$build`n"
        [IO.File]::WriteAllText((Join-Path $build 'CMakeCache.txt'), $cache)
        if ($global:StrataDeployTest.Failure -in @('configure', 'configure-old-exe')) {
            [IO.File]::WriteAllText((Join-Path $build 'strata.exe'), 'stale configure output')
            if ($global:StrataDeployTest.Failure -eq 'configure') { $global:LASTEXITCODE = 45 }
        }
        return
    }
    if ($items[0] -eq '--build') {
        $build = $items[1]
        if ($global:StrataDeployTest.Failure -ne 'missing-binary') {
            # Even a failing build deliberately leaves an executable behind.
            [IO.File]::WriteAllText((Join-Path $build 'strata.exe'), 'NEW EXECUTABLE FIXTURE')
        }
        if ($global:StrataDeployTest.Failure -eq 'build') { $global:LASTEXITCODE = 46 }
        return
    }
    throw "Unexpected cmake command: $($items -join ' ')"
}

function Invoke-Case {
    param([string]$Name, [string]$Failure = '', [switch]$Install, [switch]$ExpectSuccess)
    $caseRoot = Join-Path $testRoot $Name
    $repo = Join-Path $caseRoot 'fake-repo'
    $installRoot = Join-Path $caseRoot 'fake-install'
    New-Item -ItemType Directory -Path $repo, $installRoot | Out-Null
    $patch = Join-Path $caseRoot 'input.patch'
    [IO.File]::WriteAllText($patch, 'fixture patch; command double does not parse it')
    $target = Join-Path $installRoot 'strata.exe'
    $manifest = Join-Path $installRoot 'manifest.json'
    [IO.File]::WriteAllText($target, 'EXISTING INSTALLED EXECUTABLE')
    $oldHash = (Get-FileHash -LiteralPath $target -Algorithm SHA256).Hash.ToLowerInvariant()
    $manifestHashValue = $oldHash
    if ($Failure -eq 'manifest-mismatch') { $manifestHashValue = '0' * 64 }
    $metadata = @{ keepThis = 'untouched'; files = @(@{
        name = 'strata.exe'; sha256 = $manifestHashValue; bytes = (Get-Item -LiteralPath $target).Length
    }) }
    [IO.File]::WriteAllText($manifest, ($metadata | ConvertTo-Json -Depth 10))
    $oldManifestHash = (Get-FileHash -LiteralPath $manifest -Algorithm SHA256).Hash
    $global:StrataDeployTest = [pscustomobject]@{
        Repo = $repo; Failure = $Failure; Commands = [Collections.Generic.List[object]]::new()
    }
    $parameters = @{
        RepoDir = $repo; PatchFile = $patch; RunDir = (Join-Path $caseRoot 'review')
        ConfigureArguments = @('-G', 'Ninja', '-DSTRATA_GEOMETRY=q4_lite')
    }
    if ($Install) {
        $parameters.Install = $true
        $parameters.InstallTarget = $target
        $parameters.ManifestFile = $manifest
        $parameters.ManifestSha256Pointer = '/files/0/sha256'
        $parameters.ManifestSizePointer = '/files/0/bytes'
    }
    if ($Failure -eq 'old-build-dir') {
        $oldBuild = Join-Path $caseRoot 'old-build'
        New-Item -ItemType Directory -Path $oldBuild | Out-Null
        [IO.File]::WriteAllText((Join-Path $oldBuild 'strata.exe'), 'OLD BUILD MUST NOT BE INSTALLED')
        $parameters.BuildDir = $oldBuild
    }
    if ($Failure -eq 'redirect-source') { $parameters.ConfigureArguments = @('-S', $repo) }
    if ($Failure -eq 'artifact-escape') { $parameters.BuiltExeRelativePath = '..\stale.exe' }
    if ($Name -eq 'skip-push-compatibility') { $parameters.SkipPush = $true }
    $caught = $null
    $manifestLock = $null
    if ($Failure -eq 'manifest-replace-locked') {
        # Allow verification/backup reads, but deny the second atomic replacement.
        # This forces rollback after the executable has already been replaced.
        $manifestLock = [IO.File]::Open($manifest, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::Read)
    }
    try { & $DeploymentScript @parameters | Out-Null } catch { $caught = $_.Exception.Message }
    finally { if ($null -ne $manifestLock) { $manifestLock.Dispose() } }
    if ($ExpectSuccess) { Assert-True ($null -eq $caught) "$Name unexpectedly failed: $caught" }
    else { Assert-True ($null -ne $caught) "$Name should fail" }

    # Success/failure never authorizes a remote operation or touches the caller's index.
    foreach ($command in $global:StrataDeployTest.Commands) {
        if ($command.Program -eq 'git') {
            Assert-True ($command.Items[2] -notin @('pull', 'fetch', 'checkout', 'add', 'commit', 'push', 'tag')) 'no implicit release or broad staging'
            if ($command.Items[2] -eq 'apply') {
                Assert-True ($command.Items -contains '--index') 'patch application is index-scoped in the isolated worktree'
                Assert-True ($command.Items[1] -ne $repo) 'input repository is never patched'
            }
        }
    }
    $builds = @($global:StrataDeployTest.Commands | Where-Object { $_.Program -eq 'cmake' -and $_.Items[0] -eq '--build' })
    if ($Failure -in @('resolve', 'worktree', 'preflight', 'apply', 'dirty', 'missing-cmakelists',
                       'configure', 'configure-old-exe', 'wrong-cache-source', 'old-build-dir', 'redirect-source', 'artifact-escape')) {
        Assert-True ($builds.Count -eq 0) 'a failed preflight/configure must prevent the build'
    }
    if ($ExpectSuccess -and $Install) {
        $installedHash = (Get-FileHash -LiteralPath $target -Algorithm SHA256).Hash.ToLowerInvariant()
        Assert-True ($installedHash -ne $oldHash) 'explicit install uses the new artifact'
        $updated = [IO.File]::ReadAllText($manifest) | ConvertFrom-Json
        Assert-True ($updated.files[0].sha256 -eq $installedHash) 'manifest hash is updated and verified'
        Assert-True ($updated.files[0].bytes -eq (Get-Item -LiteralPath $target).Length) 'manifest byte size is updated'
        Assert-True ($updated.keepThis -eq 'untouched') 'unrelated manifest field is preserved'
        $backups = @(Get-ChildItem -LiteralPath $installRoot -Filter '*.bak' -File)
        Assert-True ($backups.Count -eq 2) 'one unique backup for executable and manifest'
        $exeBackup = @($backups | Where-Object { $_.Name.StartsWith('strata.exe.') })[0]
        Assert-True ((Get-FileHash -LiteralPath $exeBackup.FullName -Algorithm SHA256).Hash.ToLowerInvariant() -eq $oldHash) 'backup preserves the old executable'
    } else {
        Assert-True ((Get-FileHash -LiteralPath $target -Algorithm SHA256).Hash.ToLowerInvariant() -eq $oldHash) 'no installation on default path or failure'
        Assert-True ((Get-FileHash -LiteralPath $manifest -Algorithm SHA256).Hash -eq $oldManifestHash) 'manifest unchanged on default path or failure'
        $backupCount = @(Get-ChildItem -LiteralPath $installRoot -Filter '*.bak' -File).Count
        if ($Failure -eq 'manifest-replace-locked') {
            Assert-True ($backupCount -eq 2) 'rollback retains both recovery backups'
            Assert-True ($caught -match 'Install failed:') 'locked manifest fails at installation'
        } else {
            Assert-True ($backupCount -eq 0) 'no install backups before a successful build and valid manifest'
        }
    }
    if ($Failure -in @('resolve', 'worktree', 'preflight', 'apply', 'configure', 'build')) {
        Assert-True ($caught -match 'exit code 4[1-6]') 'native exit code is the failure reason'
    }
    Write-Host "PASS $Name" -ForegroundColor Green
    $script:passed += 1
}

try {
    Invoke-Case 'default-build-only' -ExpectSuccess
    Invoke-Case 'skip-push-compatibility' -ExpectSuccess
    foreach ($failure in @('resolve', 'worktree', 'preflight', 'apply', 'configure', 'build', 'dirty',
                            'missing-cmakelists', 'wrong-cache-source', 'configure-old-exe', 'missing-binary',
                            'old-build-dir', 'redirect-source', 'artifact-escape', 'manifest-mismatch', 'manifest-replace-locked')) {
        Invoke-Case $failure -Failure $failure -Install
    }
    Invoke-Case 'explicit-install' -Install -ExpectSuccess
    Write-Host "$passed deployment failure-injection cases passed." -ForegroundColor Green
} finally {
    if ($null -eq $originalGit) { Remove-Item Function:\global:git -ErrorAction SilentlyContinue }
    else { Set-Item Function:\global:git $originalGit.ScriptBlock }
    if ($null -eq $originalCMake) { Remove-Item Function:\global:cmake -ErrorAction SilentlyContinue }
    else { Set-Item Function:\global:cmake $originalCMake.ScriptBlock }
    Remove-Variable StrataDeployTest -Scope Global -ErrorAction SilentlyContinue
    Remove-Item -LiteralPath $testRoot -Recurse -Force -ErrorAction SilentlyContinue
}
