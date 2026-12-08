#!/usr/bin/env python3
"""Run CPU regressions and optionally the actual CUDA/Windows harnesses.

No installation, deployment, network access, or production repository mutation.
Exit 0 means all requested suites passed; unrequested hardware suites remain
explicitly not_run in the JSON report, and are never counted as passes.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--output', type=Path, default=Path('hyper_photon_regression_results.json'))
    p.add_argument('--cxx', default='g++')
    p.add_argument('--cuda', action='store_true', help='Require nvcc and a CUDA GPU; execute the device harness')
    p.add_argument('--cuda-arch', default='sm_86', choices=['sm_86', 'sm_120'])
    p.add_argument('--powershell', action='store_true', help='Require Windows PowerShell and execute the fake-command harness')
    args = p.parse_args()
    root = Path(__file__).resolve().parents[2]
    test_dir = Path(__file__).resolve().parent
    report = {
        'schema': 1,
        'scope': 'CPU header execution, production CUDA scalar helpers under host emulation, IEEE contract checks',
        'compiler': None,
        'suites': [],
        'cuda_device': {'status': 'not_run', 'reason': 'Use --cuda on a CUDA development machine.'},
        'windows_deployment': {'status': 'not_run', 'reason': 'Use --powershell on Windows; tests never install production files.'},
        'full_engine_build': {'status': 'not_run', 'reason': 'Requires the complete matching Strata checkout and its build configuration.'},
    }
    failed = False

    def source_hashes():
        paths = list((root / 'engine/include/strata/kernels').glob('*.hpp'))
        paths += [root / 'engine/src/kernels/cuda/qsa_select.cu',
                  root / 'engine/src/kernels/cuda/qsa_decode_attn.cu',
                  root / 'deploy_strata_v01110.ps1']
        paths += [f for f in test_dir.iterdir() if f.suffix in ('.py', '.cpp', '.cu', '.ps1')]
        return {str(f.relative_to(root)): hashlib.sha256(f.read_bytes()).hexdigest()
                for f in sorted(set(paths))}

    before_hashes = source_hashes()
    report['source_sha256'] = before_hashes

    def command(items, timeout=180):
        r = subprocess.run([str(v) for v in items], capture_output=True, text=True,
                           timeout=timeout, cwd=root)
        return {'command': [str(v) for v in items], 'exit_code': r.returncode,
                'stdout': r.stdout, 'stderr': r.stderr}

    try:
        compiler = shutil.which(args.cxx)
        if not compiler:
            raise RuntimeError('C++ compiler not found: ' + args.cxx)
        report['compiler'] = command([compiler, '--version'])['stdout'].splitlines()[0]
        with tempfile.TemporaryDirectory(prefix='hyper_photon_regression_') as temp:
            td = Path(temp)
            extraction = command([sys.executable, test_dir / 'cuda_extract.py', 'host', td / 'cuda_scalar_generated.hpp'])
            if extraction['exit_code']:
                raise RuntimeError('Cannot extract production scalar helpers: ' + extraction['stderr'])
            flags = ['-std=c++17', '-O2', '-UNDEBUG', '-fno-fast-math', '-frounding-math', '-ffp-contract=off',
                     '-I' + str(root / 'engine/include'), '-I' + str(td)]
            for name in ['adversarial_reference', 'cpu_regression', 'cuda_host_regression', 'deploy_value_skip_ieee']:
                print('Running ' + name + '...', flush=True)
                exe = td / (name + ('.exe' if os.name == 'nt' else ''))
                built = command([compiler, *flags, test_dir / (name + '.cpp'), '-o', exe])
                suite = {'name': name, 'compile': built, 'status': 'failed'}
                if built['exit_code'] == 0:
                    suite['run'] = command([exe])
                    if suite['run']['exit_code'] == 0:
                        suite['status'] = 'passed'
                failed |= suite['status'] != 'passed'
                report['suites'].append(suite)
                result = suite.get('run', built)
                print(suite['status'].upper() + ': ' + name, flush=True)
                if suite['status'] == 'failed':
                    print(result['stdout'] + result['stderr'], flush=True)

            if args.cuda:
                nvcc = shutil.which('nvcc')
                if not nvcc:
                    raise RuntimeError('--cuda requested but nvcc was not found')
                generated = td / 'cuda_production_generated.cuh'
                extracted = command([sys.executable, test_dir / 'cuda_extract.py', 'device', generated])
                if extracted['exit_code']:
                    raise RuntimeError('CUDA source extraction failed: ' + extracted['stderr'])
                exe = td / ('cuda_regression.exe' if os.name == 'nt' else 'cuda_regression')
                built = command([nvcc, '-std=c++17', '-O2', '-arch=' + args.cuda_arch,
                                 '-I' + str(td), '-I' + str(root / 'engine/include'),
                                 test_dir / 'cuda_regression.cu', '-o', exe])
                item = {'status': 'failed', 'compile': built, 'architecture': args.cuda_arch}
                if built['exit_code'] == 0:
                    item['run'] = command([exe])
                    if item['run']['exit_code'] == 0:
                        item['status'] = 'passed'
                failed |= item['status'] != 'passed'
                report['cuda_device'] = item

            if args.powershell:
                if os.name != 'nt':
                    raise RuntimeError('--powershell requires Windows; cross-platform execution is not the acceptance target')
                powershell = shutil.which('powershell.exe') or shutil.which('pwsh.exe')
                if not powershell:
                    raise RuntimeError('--powershell requested but no PowerShell executable was found')
                run = command([powershell, '-NoProfile', '-File', test_dir / 'deploy_failure_injection.ps1'])
                report['windows_deployment'] = {'status': 'passed' if run['exit_code'] == 0 else 'failed', 'run': run}
                failed |= run['exit_code'] != 0
    except (OSError, RuntimeError, subprocess.TimeoutExpired) as error:
        report['runner_error'] = str(error)
        failed = True
    report['sources_unchanged_during_run'] = source_hashes() == before_hashes
    failed |= not report['sources_unchanged_during_run']
    report['requested_suites_passed'] = not failed
    report['hardware_validation_complete'] = (
        report['cuda_device']['status'] == 'passed' and
        report['windows_deployment']['status'] == 'passed' and
        report['full_engine_build']['status'] == 'passed')
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(report, ensure_ascii=False, indent=2) + '\n', encoding='utf-8')
    print('Report: ' + str(args.output.resolve()), flush=True)
    return 1 if failed else 0


if __name__ == '__main__':
    raise SystemExit(main())
