#!/usr/bin/env python3
"""Exercise the real assignment sweep with a simulated no-ACK bus.

No firmware code is rewritten. The assignment/verification methods are
extracted verbatim to avoid the STM32 dependencies of the full bootstrap.
"""
from pathlib import Path
import argparse
import json
import re
import subprocess

HERE = Path(__file__).resolve().parent
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--repo', type=Path, default=HERE.parents[2])
parser.add_argument('--base', default='v9.2.0')
parser.add_argument('--cxx', default='c++', help='C++23 compiler executable')
parser.add_argument('--zig',
                    action='store_true',
                    help='use zig c++ and freestanding Wasm')
parser.add_argument('--wasm',
                    action='store_true',
                    help='use clang with freestanding Wasm')
parser.add_argument('--node', default='node')
parser.add_argument('--output-dir', type=Path)
args = parser.parse_args()
repo = args.repo.resolve()
out = (args.output_dir or repo / 'build/tests/puppy_discovery').resolve()
out.mkdir(parents=True, exist_ok=True)
template = (HERE / 'harness.cpp').read_text(encoding='utf-8')
source_path = 'src/puppies/PuppyBootstrap.cpp'
wasm = args.wasm or args.zig
names = [
    'normal discovery and optional empty slot',
    'first unacknowledged bed assignment lost',
    'two bed assignments lost',
    'first Dwarf assignment lost',
    'missing required bed is bounded and blocks later assignments',
    'persistently silent required bed cannot adopt the next address',
    'permanent contested discovery remains fatal to sweep',
    'missing required Dwarf preserves previously found bed',
    'wrong type is never accepted as required bed',
    'final address verification remains mandatory',
    'outer resets repeat the lost-first-frame problem in baseline',
]


def method(text, signature):
    start = text.index(signature)
    # Ignore brace characters inside comments and string/character literals.
    pattern = r'//[^\n]*|/\*[\s\S]*?\*/|"(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\''
    code = re.sub(pattern, lambda match: ' ' * len(match.group()), text)
    opened = code.index('{', start)
    depth, end = 1, opened + 1
    while depth:
        depth += (code[end] == '{') - (code[end] == '}')
        end += 1
    return text[start:end]


fixed = (repo / source_path).read_text(encoding='utf-8')
baseline = subprocess.check_output(
    ['git', '-C',
     str(repo), 'show', args.base + ':' + source_path]).decode()
results = {}
for name, text, define in [('baseline', baseline, '0'),
                           ('candidate', fixed, '1')]:
    methods = '\n\n'.join(
        method(text, signature) for signature in [
            'PuppyBootstrap::AddressAssignmentResult PuppyBootstrap::run_address_assignment(',
            'bool PuppyBootstrap::verify_address_assignment(',
        ])
    source = out / (name + '.cpp')
    binary = out / (name + ('.wasm' if wasm else '.exe'))
    marker = '// PRODUCTION_METHODS: the runner inserts the two verbatim production methods here.'
    if template.count(marker) != 1:
        raise RuntimeError('Missing unique production-method insertion point')
    source.write_text(template.replace(marker, methods), encoding='utf-8')
    command = [args.cxx] + (['c++'] if args.zig else [])
    command += [
        '-std=c++23', '-O1', '-Wall', '-Wextra', '-Werror',
        '-Wno-unused-parameter', '-DFIXED=' + define
    ]
    if wasm:
        command += [
            '-target',
            'wasm32-freestanding' if args.zig else 'wasm32-unknown-unknown',
            '-nostdlib', '-nostdlib++', '-fno-exceptions', '-fno-rtti',
            '-Wno-unused-but-set-variable', '-Wl,--no-entry',
            '-Wl,--export=run_tests', '-DWASM=1'
        ]
    subprocess.run(command + [str(source), '-o', str(binary)], check=True)
    if wasm:
        js = "const fs=require('fs');WebAssembly.instantiate(fs.readFileSync(process.argv[1]),{}).then(x=>console.log(x.instance.exports.run_tests()));"
        mask = int(
            subprocess.check_output(
                [args.node, '-e', js, str(binary)], text=True).strip())
        cases = [{
            'name': title,
            'passed': not bool(mask & (1 << idx))
        } for idx, title in enumerate(names)]
    else:
        run = subprocess.run([str(binary)], text=True, capture_output=True)
        (out / (name + '.log')).write_text(run.stdout + run.stderr,
                                           encoding='utf-8')
        cases = [{
            'name': line[5:].split(': ', 1)[0],
            'passed': line.startswith('PASS ')
        } for line in run.stdout.splitlines()
                 if line.startswith(('PASS ', 'FAIL '))]
    results[name] = {
        'passed': sum(case['passed'] for case in cases),
        'failed': sum(not case['passed'] for case in cases),
        'cases': cases
    }

print(json.dumps(results, indent=2))
(out / 'results.json').write_text(json.dumps(results, indent=2),
                                  encoding='utf-8')
if results['baseline']['failed'] == 0:
    raise SystemExit('Baseline did not reproduce the regression')
if results['candidate']['failed'] or len(
        results['candidate']['cases']) != len(names):
    raise SystemExit('Candidate failed regression cases')
