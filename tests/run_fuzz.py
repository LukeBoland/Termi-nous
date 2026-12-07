# Runs libFuzzer on every target in tests/fuzz_targets.h, several at once, and lists what it found.
#
# Build first (from a Developer Command Prompt):
#   cmake --preset windows-x64-fuzz && cmake --build out/build/windows-x64-fuzz --target fuzz_targets
#   cmake --preset windows-x64-debug && cmake --build out/build/windows-x64-debug --target robustness_tests
#
#   python tests\run_fuzz.py [--seconds N] [--jobs N] [target ...]
#
# Each target's corpus is kept in out\build\windows-x64-fuzz\corpus\<target> (started from its samples), and an input
# that crashes it, trips AddressSanitizer or an assertion, or runs too long is saved there as crash-*, timeout-* or
# oom-*, to rerun with `robustness_tests --input <target> <file>` (or fuzz_targets <file> with TN_FUZZ_TARGET set).
import argparse
import concurrent.futures
import os
import pathlib
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
FUZZ = ROOT / 'out' / 'build' / 'windows-x64-fuzz'
SEEDER = ROOT / 'out' / 'build' / 'windows-x64-debug' / 'robustness_tests.exe'


def targets():
    text = (ROOT / 'tests' / 'fuzz_targets.h').read_text(encoding='utf-8')
    names = []
    for line in text.splitlines():
        line = line.strip()
        if line.startswith('{"') and '", ' in line:
            name = line[2:line.index('"', 2)]
            rest = line[line.index('"', 2) + 3:]
            if rest[:1].isupper():  # {"name", Function, ...
                names.append(name)
    return names


def run(target, seconds):
    corpus = FUZZ / 'corpus' / target
    corpus.mkdir(parents=True, exist_ok=True)
    found = FUZZ / 'findings' / target
    found.mkdir(parents=True, exist_ok=True)
    env = dict(os.environ, TN_FUZZ_TARGET=target)
    log = found / 'log.txt'
    with open(log, 'w', encoding='utf-8', errors='replace') as out:
        code = subprocess.call([str(FUZZ / 'fuzz_targets.exe'), str(corpus), f'-max_total_time={seconds}',
                                '-max_len=65536', '-timeout=20', '-rss_limit_mb=4096', '-print_final_stats=1',
                                f'-artifact_prefix={found}{os.sep}'],
                               cwd=FUZZ, env=env, stdout=out, stderr=subprocess.STDOUT)
    stats = [l.strip() for l in log.read_text(encoding='utf-8', errors='replace').splitlines()
             if l.startswith('stat::number_of_executed_units') or 'ERROR:' in l or 'SUMMARY:' in l
             or 'Assertion failed' in l]
    artifacts = [p.name for p in found.iterdir() if p.name != 'log.txt']
    return target, code, stats, artifacts


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--seconds', type=int, default=180)
    parser.add_argument('--jobs', type=int, default=8)
    parser.add_argument('names', nargs='*')
    args = parser.parse_args()
    if not (FUZZ / 'fuzz_targets.exe').exists():
        sys.exit('Build fuzz_targets first (see the top of this file).')
    if SEEDER.exists():
        subprocess.call([str(SEEDER), '--write-seeds', str(FUZZ / 'corpus')], stdout=subprocess.DEVNULL)
    names = args.names or targets()
    failed = 0
    with concurrent.futures.ThreadPoolExecutor(args.jobs) as pool:
        for target, code, stats, artifacts in pool.map(lambda t: run(t, args.seconds), names):
            ok = code == 0 and not artifacts
            failed += not ok
            print(f"{'ok  ' if ok else 'FAIL'}   {target:22} exit {code}  {' '.join(stats)[:300]}"
                  + (f"\n       found: {', '.join(artifacts)}" if artifacts else ''), flush=True)
    print(f'{len(names)} targets, {failed} with findings')
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
