"""Run the libFuzzer targets (test-strategy §6) with clang, the fixtures as their corpus.

    python3 harness/libfuzzer.py SECONDS      # each target for SECONDS; a finding fails the run

CI runs it for 60 s per target, and for an hour before a release. A crash leaves its input in
tests/.build/fuzz-<target>/; minimise it and make it a fixture with its own regression test.
"""
import shutil
import subprocess
import sys

from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))

from harness import build, fuzz  # noqa: E402

TARGETS = {1: 'parser', 2: 'uacset reader', 3: 'RANGE answers', 4: 'feedback decoder', 5: 'status decoder'}


def corpus(target, directory):
    """Seed a target's corpus from the fixtures."""
    directory.mkdir(parents=True, exist_ok=True)
    for fixture in sorted((build.TESTS / 'fixtures').glob('*.uacset')):
        text = fixture.read_text(encoding='latin-1')
        (directory / fixture.stem).write_bytes(fuzz.seed(target, text))


def binary(target):
    """Build one target with libFuzzer."""
    program = build.OUT / f'libfuzzer{target}'
    sources = build.class_sources() + [s for s in build.host_sources() if s.name not in ('api.c', 'api_pure.c',
                                                                                         'api_settings.c')]
    command = ['clang', '-std=gnu23', '-O1', '-g', '-fsanitize=fuzzer,address,undefined',
               f'-DUAC_FUZZ_TARGET={target}', *build.include_flags(), '-o', str(program),
               str(build.TESTS / 'fuzz' / 'libfuzzer.c'), *map(str, sources)]
    subprocess.run(command, check=True)
    return program


def main():
    seconds = int(sys.argv[1]) if len(sys.argv) > 1 else 60
    if not shutil.which('clang'):
        sys.exit('clang is not installed')
    build.OUT.mkdir(exist_ok=True)
    failed = []
    for target, name in TARGETS.items():
        directory = build.OUT / f'fuzz-{target}'
        corpus(target, directory / 'corpus')
        result = subprocess.run([str(binary(target)), f'-max_total_time={seconds}', f'-artifact_prefix={directory}/',
                                 str(directory / 'corpus')])
        print(f'{name}: {"finding" if result.returncode else "clean"}')
        failed += [name] if result.returncode else []
    sys.exit(1 if failed else 0)


if __name__ == '__main__':
    main()
