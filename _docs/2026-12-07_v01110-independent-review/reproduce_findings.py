#!/usr/bin/env python3
"""Reproduce independent review findings without CUDA or modifying the package.

Usage: python3 reproduce_findings.py /path/to/extracted/package --output results.json
The float model uses binary32 arithmetic and directed addition/subtraction.
The optional real-header checks need g++ and run only local CPU programs.
Exit code 0 means the audit completed, NOT that the supplied implementation passed.
"""
import argparse
import hashlib
import json
import shutil
import struct
import subprocess
import tempfile
from pathlib import Path


def f32(x):
    return struct.unpack('<f', struct.pack('<f', float(x)))[0]


def next_up(x):
    bits = struct.unpack('<I', struct.pack('<f', x))[0]
    if x == 0:
        bits = 1
    else:
        bits += 1 if x > 0 else -1
    return struct.unpack('<f', struct.pack('<I', bits))[0]


def add_ru(a, b):
    exact = float(a) + float(b)
    rounded = f32(exact)
    return next_up(rounded) if rounded < exact else rounded


def sub_rd(a, b):
    exact = float(a) - float(b)
    rounded = f32(exact)
    return -next_up(-rounded) if rounded > exact else rounded


def cuda_bound_model():
    u = 2.0 ** -23
    queries = [(f32(1 + 2*u), f32(1 + u)),
               (f32(1 + 3*u), f32(1 + 2*u)), (0., 0.), (0., 0.)]

    def dot(q, key):
        return f32(f32(q[0]*key[0]) + f32(q[1]*key[1]))

    def bounds(key):
        ind_hi = ind_lo = score = 0.0
        for q in queries:
            d = dot(q, key)
            e = f32(f32(1e-5)*f32(abs(d)+1.0))
            hi, lo = add_ru(d, e), sub_rd(d, e)
            if hi > 0:
                ind_hi = add_ru(ind_hi, hi)
            if lo > 0:
                ind_lo = sub_rd(ind_lo, -lo)
            score = f32(score + max(d, 0.0))
        joint_hi, joint_lo = 0.0, ind_lo
        for mask in range(1, 16):
            qsum = [0.0, 0.0]
            for h in range(4):
                if mask & (1 << h):
                    qsum = [f32(qsum[d]+queries[h][d]) for d in range(2)]
            d = dot(qsum, key)
            e = f32(f32(1e-5)*f32(abs(d)+1.0))
            joint_hi = max(joint_hi, add_ru(d, e))
            joint_lo = max(joint_lo, sub_rd(d, e))
        return dict(score=score, upper=min(ind_hi, joint_hi),
                    lower=joint_lo, independent_upper=ind_hi)

    target = bounds((f32(2**20), -f32(2**20)))
    rival = bounds((f32(0.1), 0.0))
    tau = rival['lower']
    cutoff = f32(tau - max(f32(1e-5), f32(f32(1e-5)*abs(tau))))
    return dict(scope='CPU binary32 model of the supplied CUDA formula; no CUDA execution',
                package_function='photon_joint_box_ball_bounds',
                target=target, rival=rival, tau2=tau, cutoff=cutoff,
                invalid_upper=target['upper'] < target['score'],
                inverted_interval=target['upper'] < target['lower'],
                winner_would_be_pruned=target['upper'] < cutoff)


CPP = r'''
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <iomanip>
#include <iostream>
#include <random>
#include <vector>
#include "strata/kernels/hyper_photon_spacetime.hpp"
#include "strata/kernels/photon_spectral_qmc.hpp"

static void bits(const char* name, const std::vector<float>& xs) {
    std::cout << name << "=";
    for (float x: xs) { uint32_t n; std::memcpy(&n,&x,4); std::cout << n << ","; }
    std::cout << "\n";
}
int main() {
    {
        float keys[]={1,2,100}, q[]={1};
        strata::kernels::HyperPhotonSpacetimeIndex index(1,1);
        index.build(keys,2);
        auto ids=index.select_topk_exact(keys,3,q,1,1);
        std::cout << "APPEND returned=" << ids[0] << " expected=2\n";
    }
    {
        std::mt19937 rng(19);
        std::normal_distribution<float> ga(0,1);
        constexpr int d=4,n=32;
        std::vector<float> v(d), keys(n*d), q(d);
        for(float& x:v) x=ga(rng);
        for(float& x:q) x=ga(rng)*100.f;
        for(int b=0;b<n;++b) {
            float a=ga(rng);
            for(int j=0;j<d;++j) keys[b*d+j]=100.f*(a*v[j]+1e-5f*ga(rng));
        }
        strata::kernels::SpectralSubspaceIndex index;
        index.build(keys.data(),n,d,d,2);
        auto got=index.select_topk_exact(keys.data(),q.data(),1,4);
        std::vector<std::pair<float,int>> reference;
        for(int b=0;b<n;++b) {
            float score=0;
            for(int j=0;j<d;++j) score+=keys[b*d+j]*q[j];
            reference.emplace_back(std::max(0.f,score),b);
        }
        std::sort(reference.begin(),reference.end(),[](auto a,auto b){
            return a.first!=b.first ? a.first>b.first : a.second<b.second;
        });
        std::cout << "SPECTRAL got=";
        for(auto id:got) std::cout << id << ",";
        std::cout << " reference=";
        for(int i=0;i<4;++i) std::cout << reference[i].second << ",";
        std::cout << "\n";
        // Preserve exact input bits: normal_distribution differs across C++ libraries.
        bits("spectral_keys_binary32_bits",keys);
        bits("spectral_query_binary32_bits",q);
    }
}
'''


def header_checks(package):
    compiler = shutil.which('g++')
    if compiler is None:
        return {'status': 'not_run', 'reason': 'g++ is unavailable'}
    paths = ['engine/include/strata/kernels/hyper_photon_spacetime.hpp',
             'engine/include/strata/kernels/photon_spectral_qmc.hpp']
    hashes = {p: hashlib.sha256((package/p).read_bytes()).hexdigest() for p in paths}
    with tempfile.TemporaryDirectory(prefix='hyper_photon_review_') as td:
        binary = Path(td)/'header_probe'
        command = [compiler, '-std=c++17', '-O2', '-ffp-contract=off',
                   '-I'+str(package/'engine/include'), '-x', 'c++', '-', '-o', str(binary)]
        built = subprocess.run(command,input=CPP,text=True,capture_output=True,timeout=60)
        result = {'scope':'CPU execution of the supplied headers; not a GPU test',
                  'source_sha256':hashes,'compile_returncode':built.returncode,
                  'compile_stderr':built.stderr}
        if built.returncode == 0:
            ran = subprocess.run([str(binary)],text=True,capture_output=True,timeout=20)
            result.update(run_returncode=ran.returncode,stdout=ran.stdout,stderr=ran.stderr)
        return result


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('package',type=Path)
    parser.add_argument('--output',type=Path)
    args=parser.parse_args()
    report={'cuda_bound_formula':cuda_bound_model(),
            'cpu_header_checks':header_checks(args.package.resolve())}
    content=json.dumps(report,ensure_ascii=False,indent=2)+'\n'
    if args.output:
        args.output.write_text(content,encoding='utf-8')
    print(content,end='')


if __name__=='__main__':
    main()
