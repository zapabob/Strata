param(
    [Parameter(Mandatory)][ValidatePattern('^[0-9a-f]{40}$')][string]$SourceSha,
    [Parameter(Mandatory)][ValidatePattern('^[0-9a-f]{40}$')][string]$EngineTree,
    [Parameter(Mandatory)][string]$Source,
    [ValidateRange(1,2)][int]$RequestedJobs=1
)
$ErrorActionPreference='Stop'
Set-StrictMode -Version Latest
$PSNativeCommandUseErrorActionPreference=$false
function Assert-Exit([string]$what) { if ($LASTEXITCODE -ne 0) { throw "$what failed ($LASTEXITCODE)" } }
function Space-Free { (Get-PSDrive -Name ([IO.Path]::GetPathRoot($script:work).Substring(0,1))).Free }
function Capacity {
    $os=Get-CimInstance Win32_OperatingSystem
    return @{ram=[int64]$os.FreePhysicalMemory*1KB; commit=[int64]$os.FreeVirtualMemory*1KB}
}
function Run-Guarded([string]$exe,[string[]]$argv,[string]$log) {
    $pi=[Diagnostics.ProcessStartInfo]::new($exe)
    $pi.UseShellExecute=$false; $pi.CreateNoWindow=$true
    $pi.RedirectStandardOutput=$true; $pi.RedirectStandardError=$true
    foreach($a in $argv) { $pi.ArgumentList.Add($a) }
    $p=[Diagnostics.Process]::new(); $p.StartInfo=$pi
    if (!$p.Start()) { throw 'Cannot start build process' }
    $stdout=$p.StandardOutput.ReadToEndAsync(); $stderr=$p.StandardError.ReadToEndAsync()
    try {
        while (!$p.WaitForExit(2000)) {
            $cap=Capacity
            # Ephemeral-runner emergency reserve, not the desktop's service-protection floors.
            if ($cap.ram -lt 768MB -or $cap.commit -lt 1GB -or (Space-Free) -lt 1GB) {
                & taskkill.exe /PID $p.Id /T /F | Out-Null
                throw 'Hosted build stopped: emergency RAM/commit/disk reserve reached'
            }
        }
        $allOutput=$stdout.GetAwaiter().GetResult()+$stderr.GetAwaiter().GetResult()
        $allOutput | Set-Content -LiteralPath $log
        if ($p.ExitCode -ne 0) {
            # Only compiler/configuration diagnostics; replace runner paths and redact common credential syntax.
            $tail=($allOutput -split '\r?\n' | Select-Object -Last 90) -join "`n"
            $tail=$tail.Replace($script:work,'<build>').Replace($script:Source,'<source>')
            $tail=$tail -replace '(?i)(bearer\s+|(?:token|password|secret|api[_-]?key)\s*[:=]\s*)\S+','$1<redacted>'
            Write-Output $tail
            throw "Native build failed ($($p.ExitCode)); sanitized diagnostic tail printed above"
        }
    } finally { $p.Dispose() }
}
$Source=(Resolve-Path -LiteralPath $Source).Path
$head=(& git -C $Source rev-parse HEAD).Trim(); Assert-Exit 'Source identity'
$tree=(& git -C $Source rev-parse 'HEAD:engine').Trim(); Assert-Exit 'Engine tree identity'
if ($head -cne $SourceSha -or $tree -cne $EngineTree) { throw 'Frozen source receipt does not match checkout' }
if (@(& git -C $Source status --porcelain).Count) { throw 'Source checkout must be clean' }
$cmakeSource=Get-Content -Raw -LiteralPath "$Source/engine/CMakeLists.txt"
if ($cmakeSource -notmatch 'project\(strata VERSION 0\.9\.0\s') { throw 'Expected native source version 0.9.0' }
# Match nativeSources(engineRoot) byte-for-byte and preserve its localeCompare key order.
# This is trusted workflow-owned hashing code, not an imported script from source input.
$nativeHasher=@'
import {createHash} from 'node:crypto';
import {existsSync,readFileSync,readdirSync} from 'node:fs';
import {join,relative} from 'node:path';
const root=process.argv[1];
function files(root){return readdirSync(root,{withFileTypes:true}).sort((a,b)=>a.name.localeCompare(b.name)).flatMap(e=>{
 if(e.name==='__pycache__'||e.name.endsWith('.pyc'))return [];
 const p=join(root,e.name);if(e.isSymbolicLink())throw Error('Linked build input');
 return e.isDirectory()?files(p):[p];
});}
const dirs=['src','include','cmake','spin8/src','spin8/include','spin8/third_party','tqcodec/src','tqcodec/include','third_party/strata-ggml'];
const paths=dirs.filter(d=>existsSync(join(root,d))).flatMap(d=>files(join(root,d)));
for(const n of ['CMakeLists.txt','spin8/CMakeLists.txt','tqcodec/CMakeLists.txt','third_party/ggml/VERSION.txt'])if(existsSync(join(root,n)))paths.push(join(root,n));
const entries=paths.map(p=>[relative(root,p).replaceAll('\\','/'),createHash('sha256').update(readFileSync(p)).digest('hex')]).sort(([a],[b])=>a.localeCompare(b));
process.stdout.write(JSON.stringify(Object.fromEntries(entries)));
'@
$sourcesJson=& node --input-type=module -e $nativeHasher "$Source/engine"; Assert-Exit 'Snapshot exact native sources'
$sources=$sourcesJson | ConvertFrom-Json -AsHashtable
$work=Join-Path $env:RUNNER_TEMP "strata-native-$env:GITHUB_RUN_ID-$env:GITHUB_RUN_ATTEMPT"
if (Test-Path -LiteralPath $work) { throw 'Refusing to reuse a prior hosted build directory' }
New-Item -ItemType Directory -Path $work | Out-Null
$toolkit=Join-Path $work 'cuda'; $build=Join-Path $work 'build'
$artifact=Join-Path $env:GITHUB_WORKSPACE 'native-artifact'
if (Test-Path -LiteralPath $artifact) { throw 'Artifact directory already exists' }
New-Item -ItemType Directory -Path $toolkit,$artifact | Out-Null
$lock=Get-Content -Raw -LiteralPath "$PSScriptRoot/cuda-redist-lock.json" | ConvertFrom-Json
if ($lock.release -cne '13.5.0' -or $lock.compiler -cne '13.5.37') { throw 'Unexpected CUDA lock' }
$downloadBytes=($lock.packages | Measure-Object -Property bytes -Sum).Sum
$expandBytes=($lock.packages | Measure-Object -Property expandedBytes -Sum).Sum
# Includes compressed downloads, two copies during component staging, a 6 GiB build
# allowance and a 1 GiB emergency reserve. Fail before download; never clean the image.
$spaceBudget=[int64]($downloadBytes+2*$expandBytes+7GB)
$initialFree=Space-Free
if ($initialFree -lt $spaceBudget) { throw "Runner has insufficient disk for planned $spaceBudget byte budget" }
$cap=Capacity
if ($cap.ram -lt 3GB -or $cap.commit -lt 4GB) { throw 'Insufficient capacity for even one CUDA compiler worker' }
$jobs=if ($RequestedJobs -eq 2 -and $cap.ram -ge 8GB -and $cap.commit -ge 10GB) {2} else {1}
$vswhere=Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio/Installer/vswhere.exe'
$vs=(& $vswhere -latest -products '*' -version '[17.0,18.0)' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath).Trim()
Assert-Exit 'Find VS2022'; if (!$vs) { throw 'VS2022 x64 tools not available' }
Import-Module "$vs/Common7/Tools/Microsoft.VisualStudio.DevShell.dll"
Enter-VsDevShell -VsInstallPath $vs -SkipAutomaticLocation -DevCmdArguments '-arch=amd64 -host_arch=amd64 -vcvars_ver=14.44' | Out-Null
if ($env:VCToolsVersion -notmatch '^14\.44\.') { throw 'Expected MSVC 14.44 without unsupported-compiler override' }
$clVersion=(& cl.exe 2>&1 | Out-String).Trim()
$cmake=(Get-Command cmake.exe).Source; $ninja=(Get-Command ninja.exe).Source
foreach ($pkg in $lock.packages) {
    $url='https://developer.download.nvidia.com/compute/cuda/redist/'+$pkg.relativePath
    $archive=Join-Path $work "$($pkg.name).zip"
    Invoke-WebRequest -Uri $url -OutFile $archive
    if ((Get-Item -LiteralPath $archive).Length -ne $pkg.bytes -or (Get-FileHash -Algorithm SHA256 -LiteralPath $archive).Hash.ToLowerInvariant() -cne $pkg.sha256) { throw "Download integrity failed: $($pkg.name)" }
    $extract=Join-Path $work "extract-$($pkg.name)"
    Expand-Archive -LiteralPath $archive -DestinationPath $extract
    $top=@(Get-ChildItem -LiteralPath $extract -Directory)
    if ($top.Count -ne 1 -or $top[0].Name -cne $pkg.archiveRoot) { throw 'Unexpected NVIDIA archive layout' }
    & robocopy.exe $top[0].FullName $toolkit /E /NFL /NDL /NJH /NJS /NP | Out-Null
    if ($LASTEXITCODE -ge 8) { throw 'CUDA component staging failed' }
    # Only this newly created extraction directory can be removed.
    $resolvedExtract=(Resolve-Path -LiteralPath $extract).Path
    $resolvedWork=(Resolve-Path -LiteralPath $work).Path.TrimEnd('\')+'\'
    if (!$resolvedExtract.StartsWith($resolvedWork,[StringComparison]::OrdinalIgnoreCase)) { throw 'Extraction escaped staging directory' }
    Remove-Item -LiteralPath $resolvedExtract -Recurse -Force
    Remove-Item -LiteralPath $archive -Force
}
foreach($file in 'bin/nvcc.exe','bin/cuobjdump.exe','nvvm/bin/cicc.exe','nvvm/libdevice/libdevice.10.bc','include/cuda_runtime.h','include/crt/host_config.h','lib/x64/cudart.lib','lib/x64/cublas.lib','bin/x64/cudart64_13.dll','bin/x64/cublas64_13.dll','bin/x64/cublasLt64_13.dll') {
    if (!(Test-Path -LiteralPath "$toolkit/$file")) { throw "Missing staged CUDA component: $file" }
}
# Prevent accidental discovery of another preinstalled toolkit. Never copy a driver.
Get-ChildItem Env: | Where-Object { $_.Name -match '^CUDA_PATH(_V.*)?$' } | ForEach-Object { Remove-Item -LiteralPath "Env:$($_.Name)" }
$env:CUDA_PATH=$toolkit; $env:CUDACXX="$toolkit/bin/nvcc.exe"
$env:PATH="$toolkit/bin;$toolkit/bin/x64;"+$env:PATH
$nvccVersion=(& "$toolkit/bin/nvcc.exe" --version | Out-String).Trim(); Assert-Exit 'nvcc version'
if ($nvccVersion -notmatch 'V13\.5\.37\b') { throw 'Compiler version mismatch' }
if ((Space-Free) -lt 7GB) { throw 'Insufficient disk after toolkit staging' }
$flags=@('-G','Ninja',"-DCMAKE_MAKE_PROGRAM=$ninja",'-DCMAKE_BUILD_TYPE=Release',
    "-DCMAKE_CUDA_COMPILER=$toolkit/bin/nvcc.exe","-DCUDAToolkit_ROOT=$toolkit",'-DCMAKE_CUDA_RUNTIME_LIBRARY=Shared',
    '-DCMAKE_CUDA_ARCHITECTURES=86-real;120-real;120-virtual','-DSTRATA_ENABLE_CUDA=ON','-DSTRATA_ENABLE_HIP=OFF',
    '-DSTRATA_ENABLE_SYCL=OFF','-DSTRATA_BUILD_TESTS=OFF','-DSTRATA_BUILD_CONVERSATION_TESTS=OFF',
    '-DSTRATA_BUILD_INKLING2=ON','-DSTRATA_BUILD_HY4_FLASH=ON','-DSTRATA_BUILD_HY4=OFF',
    '-DSTRATA_BUILD_DSV41=OFF','-DSTRATA_ENABLE_SPIN8=OFF','-DSTRATA_PORTABLE=ON',
    '-DSTRATA_NATIVE_EXPERTS=ON','-DSTRATA_OWN_CPU_QUANT=ON')
Run-Guarded $cmake (@('-S',"$Source/engine",'-B',$build)+$flags) "$work/configure.log"
$cache=Get-Content -Raw -LiteralPath "$build/CMakeCache.txt"
if ($cache -notmatch 'CMAKE_CUDA_ARCHITECTURES:STRING=86-real;120-real;120-virtual') { throw 'Architecture cache mismatch' }
if ($cache -notmatch 'CMAKE_CUDA_RUNTIME_LIBRARY:(UNINITIALIZED|STRING)=Shared') { throw 'Shared CUDA runtime cache mismatch' }
# CMake compiler rules must preserve the source's STRATA_PORTABLE /MT contract.
$rules=Get-Content -Raw -LiteralPath "$build/CMakeFiles/rules.ninja"
if ($rules -notmatch 'nvcc') { throw 'Missing CUDA compiler rule' }
Run-Guarded $cmake @('--build',$build,'--target','strata','strata-inkling','--parallel',"$jobs") "$work/build.log"
$binaryRecords=@()
foreach($name in 'strata','strata-inkling') {
    $files=@(Get-ChildItem -LiteralPath $build -Recurse -File -Filter "$name.exe")
    if ($files.Count -ne 1) { throw "Expected one $name.exe" }
    $exe=$files[0].FullName
    $probe=[Diagnostics.ProcessStartInfo]::new($exe)
    $probe.ArgumentList.Add('--version'); $probe.UseShellExecute=$false; $probe.CreateNoWindow=$true
    $probe.RedirectStandardOutput=$true; $probe.RedirectStandardError=$true
    $p=[Diagnostics.Process]::Start($probe)
    $outTask=$p.StandardOutput.ReadToEndAsync(); $errTask=$p.StandardError.ReadToEndAsync()
    if (!$p.WaitForExit(30000)) { $p.Kill($true); throw 'Version probe timed out' }
    $version=($outTask.GetAwaiter().GetResult()+$errTask.GetAwaiter().GetResult()).Trim()
    if ($p.ExitCode -ne 0 -or $version -notmatch '(^|\s)0\.9\.0(\s|$)') { throw "Version probe failed: $name" }
    $p.Dispose()
    $dependencies=(& dumpbin.exe /DEPENDENTS $exe | Out-String); Assert-Exit 'PE import inspection'
    $dlls=@([regex]::Matches($dependencies,'(?im)^\s+([\w.-]+\.dll)\s*$') | ForEach-Object {$_.Groups[1].Value} | Sort-Object -Unique)
    if (($dlls -join ';') -notmatch '(?i)cudart64_13\.dll') { throw 'Missing shared CUDA import' }
    if (($dlls -join ';') -match '(?i)(vcruntime|msvcp)\d') { throw 'Unexpected dynamic MSVC runtime import' }
    $arch=(& "$toolkit/bin/cuobjdump.exe" --list-elf $exe | Out-String); Assert-Exit 'CUDA architecture inspection'
    if ($arch -notmatch 'sm_86' -or $arch -notmatch 'sm_120') { throw 'Missing expected native CUDA image' }
    $ptx=(& "$toolkit/bin/cuobjdump.exe" --list-ptx $exe | Out-String); Assert-Exit 'PTX inspection'
    if ($ptx -notmatch '120') { throw 'Missing SM120 forward PTX image' }
    Copy-Item -LiteralPath $exe -Destination "$artifact/$name.exe"
    $binaryRecords+=@{name="$name.exe";sha256=(Get-FileHash -LiteralPath $exe -Algorithm SHA256).Hash.ToLowerInvariant();bytes=$files[0].Length;version=$version;imports=$dlls;nativeImages=@('sm_86','sm_120');ptx='120'}
    @{schema=1;version='0.9.0';entrypoint="$name.exe";sha256=$binaryRecords[-1].sha256;
      sources=$sources;sourceCommit=$SourceSha;engineTree=$EngineTree;executableVersion=$version;
      releaseQualified=$false;sourceTreeDirty=$false;
      recipe=@{portable=$true;cudaArchs='86-real;120-real;120-virtual';cuda='13.5.37';compiler='MSVC 14.44';requestedJobs=$RequestedJobs;jobs=$jobs}
    } | ConvertTo-Json -Depth 10 | Set-Content -LiteralPath "$artifact/$name-build.json" -Encoding utf8
}
if (@(& git -C $Source status --porcelain -- engine).Count) { throw 'Build mutated frozen engine source' }
$afterJson=& node --input-type=module -e $nativeHasher "$Source/engine"; Assert-Exit 'Recheck exact native sources'
if ($sourcesJson -cne $afterJson) { throw 'Compiled source bytes changed during build' }
$receipt=@{schema=1;sourceCommit=$SourceSha;engineTree=$EngineTree;version='0.9.0';releaseQualified=$false;
    imageOS=$env:ImageOS;imageVersion=$env:ImageVersion;msvc=$env:VCToolsVersion;nvcc=$nvccVersion;
    compilerRuntime='MSVC static /MT; CUDA Shared';cudaArchs='86-real;120-real;120-virtual';
    requestedJobs=$RequestedJobs;jobs=$jobs;initialFreeBytes=$initialFree;diskBudgetBytes=$spaceBudget;
    sourceBuildFlags=@($flags | Where-Object {$_ -notmatch 'CMAKE_MAKE_PROGRAM=|CMAKE_CUDA_COMPILER=|CUDAToolkit_ROOT='});
    cudaLockSha256=(Get-FileHash -LiteralPath "$PSScriptRoot/cuda-redist-lock.json" -Algorithm SHA256).Hash.ToLowerInvariant();
    sources=$sources;binaries=$binaryRecords;gpuInference='NOT_RUN: hosted runner has no qualifying GPU';
    localNumericalAcceptance='NOT_RUN';authenticode='NOT_SIGNED';publication='NOT_PERFORMED'}
$receipt | ConvertTo-Json -Depth 10 | Set-Content -LiteralPath "$artifact/receipt.json" -Encoding utf8
'These unsigned candidate binaries require local verification and matching CUDA 13 runtime DLLs. No model weights, drivers, credentials, signing keys or private logs are included.' | Set-Content -LiteralPath "$artifact/README.txt"
