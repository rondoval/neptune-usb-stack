"""A suite on its class (or neptune.library, or neptune.vhi) as it was at a commit, or at each commit of a
range: a suite's `run.sh rev`.

`run.sh rev <commit> [pytest options]` runs the host tier on that commit's class with today's tests: a new
test should fail on the commit before its fix. `run.sh rev <from>..<to> [pytest options]` runs it at <from>,
then at each commit after it up to <to> that changes what the suite builds (the class, include/,
neptune_class/, neptune.library/; the suite's folder and clstest do not count), and lists the tests each commit
makes pass or fail: a series checked commit by commit. The exit status is that of the last run.

The commit's tree is exported once, by git archive, into the suite's .build/rev/<commit>/; git archive only
reads the repository. The suite's folder and clstest are laid over the export from the working tree,
uncommitted changes included, so the tests and the harness are today's and the class, its headers, the blocks
and neptune.sfd are the commit's. The suite's own run.sh host runs there with the working tree's venv and
toolchain image. The headers the working tree's suite copied out of the image are shared; sfdc's prototypes
are made from the commit's SFD. In a range, each run's output goes to rev.log beside its export. Delete
.build/rev to export again.
"""
import io
import os
import pathlib
import shutil
import subprocess
import sys
import tarfile
import xml.etree.ElementTree as ElementTree

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))

from clstest import framework, toolchain  # noqa: E402

# What a suite builds from besides its class folder: a commit that changes none of these gives its parent's results
SHARED_SOURCES = ['include', 'neptune_class', 'neptune.library']

# A suite folder's local files, never laid over an export: the venv, the build, the caches, the hardware runs
LOCAL = ('.venv', '.build', '.hypothesis', '.pytest_cache', '__pycache__', 'runs')

USAGE = 'usage: run.sh rev <commit>|<from>..<to> [pytest options]'


def git(*args):
    """A git command's output, run on the working tree's repository."""
    return subprocess.run(['git', '-C', str(framework.NEPTUNE), *args], capture_output=True, text=True,
                          check=True).stdout


def commit_id(name):
    """The full id of the commit a name gives; exits with git's complaint when it names none."""
    result = subprocess.run(['git', '-C', str(framework.NEPTUNE), 'rev-parse', '--verify', '--quiet',
                             f'{name}^{{commit}}'], capture_output=True, text=True)
    if result.returncode:
        raise SystemExit(f'rev: no commit named {name}')
    return result.stdout.strip()


def commits(spec, class_dir):
    """The commits to run, oldest first: the one named, or a range's base and the commits after it that change
    what the suite builds."""
    if '...' in spec:
        raise SystemExit(f'rev: a range is <from>..<to>\n{USAGE}')
    if '..' not in spec:
        return [commit_id(spec)]
    base, end = spec.split('..', 1)
    folder = class_dir.relative_to(framework.NEPTUNE)
    paths = [str(folder), f':(exclude){folder}/tests', *SHARED_SOURCES, ':(exclude)neptune_class/clstest']
    after = git('rev-list', '--reverse', f'{commit_id(base or "HEAD")}..{commit_id(end or "HEAD")}', '--',
                *paths).split()
    return [commit_id(base or 'HEAD'), *after]


def export(commit, root):
    """The commit's tree in the root folder, exported the first time."""
    done = root / '.exported'
    if done.exists():
        return root
    shutil.rmtree(root, ignore_errors=True)
    root.mkdir(parents=True)
    archive = subprocess.run(['git', '-C', str(framework.NEPTUNE), 'archive', '--format=tar', commit],
                             capture_output=True, check=True).stdout
    with tarfile.open(fileobj=io.BytesIO(archive)) as tar:
        tar.extractall(root, filter='data')
    done.touch()
    return root


def link(path, target):
    """A symbolic link at path to target, unless something is there already."""
    if path.is_symlink() or path.exists():
        return
    path.parent.mkdir(parents=True, exist_ok=True)
    path.symlink_to(target)


def overlay(root, suite):
    """Lay the working tree's suite folder and clstest over an exported tree, keeping the export's own local
    files (its builds), and link the working tree's venv and image headers; return the suite folder there."""
    target = root / suite.relative_to(framework.NEPTUNE)
    if target.exists():
        for entry in target.iterdir():
            if entry.name in LOCAL:
                continue
            if entry.is_dir() and not entry.is_symlink():
                shutil.rmtree(entry)
            else:
                entry.unlink()
    shutil.copytree(suite, target, ignore=shutil.ignore_patterns(*LOCAL), dirs_exist_ok=True)
    clstest = root / 'neptune_class' / 'clstest'
    shutil.rmtree(clstest, ignore_errors=True)
    shutil.copytree(framework.FRAMEWORK / 'clstest', clstest, ignore=shutil.ignore_patterns('__pycache__'))
    link(target / '.venv', suite / '.venv')
    # the headers copied out of the image are the same at every commit; sfd-include is made from the commit's
    for headers in (suite / '.build').glob('*-include'):
        if headers.name != 'sfd-include':
            link(target / '.build' / headers.name, headers)
    return target


def prepare(commit, suite):
    """The suite folder in the commit's export, the working tree's suite laid over it; None if the commit has
    no such class."""
    folder = suite.parent.relative_to(framework.NEPTUNE)
    if subprocess.run(['git', '-C', str(framework.NEPTUNE), 'cat-file', '-e', f'{commit}:{folder}'],
                      capture_output=True).returncode:
        return None
    return overlay(export(commit, suite / '.build' / 'rev' / commit[:12]), suite)


def run(target, options, report=None):
    """The suite's host tier in an export; its exit status. With a report path, quiet: the output goes into
    rev.log beside the export, and the results into the report as JUnit XML."""
    command = [str(target / 'run.sh'), 'host', *options]
    env = dict(os.environ, NEPTUNE_BUILD_IMAGE=toolchain.image())
    if report is None:
        return subprocess.run(command, cwd=target, env=env).returncode
    report.unlink(missing_ok=True)
    with open(report.with_name('rev.log'), 'w') as log:
        return subprocess.run([*command, '-q', f'--junitxml={report}'], cwd=target, env=env, stdout=log,
                              stderr=subprocess.STDOUT).returncode


def outcome(report):
    """A run's results from its JUnit report: (the failed tests by id, failures and errors alike, how many ran,
    how many were skipped); None if the run wrote no report."""
    if not report.exists():
        return None
    failed, ran, skipped = set(), 0, 0
    for case in ElementTree.parse(report).getroot().iter('testcase'):
        ran += 1
        if case.find('failure') is not None or case.find('error') is not None:
            failed.add(f"{case.get('classname')}::{case.get('name')}")
        elif case.find('skipped') is not None:
            skipped += 1
    return failed, ran, skipped


def summary(result):
    """A run's results in a few words."""
    if result is None:
        return 'did not run'
    failed, ran, skipped = result
    parts = [f'{count} {word}' for count, word in ((len(failed), 'failed'), (ran - len(failed) - skipped, 'passed'),
                                                   (skipped, 'skipped')) if count]
    return ', '.join(parts) or 'no tests'


def series(suite, chosen, options):
    """Run each commit in turn and print a line for it, with the tests it makes pass or fail against the last
    commit that ran; the exit status of the last run."""
    print(f'{len(chosen)} commit{"s" if len(chosen) > 1 else ""}, the base first; a first export takes a few seconds',
          flush=True)
    status, previous = 0, None
    for number, commit in enumerate(chosen):
        subject = git('log', '-1', '--format=%s', commit).strip()
        if number == 0:
            subject = f'(base) {subject}'
        target = prepare(commit, suite)
        if target is None:
            print(f'{commit[:9]}  {"no such class":<30}  {subject}', flush=True)
            continue
        report = target.parents[2] / 'rev.xml'
        status = run(target, options, report)
        result = outcome(report)
        print(f'{commit[:9]}  {summary(result):<30}  {subject}', flush=True)
        if result is None:
            print(f'           see {report.with_name("rev.log")}', flush=True)
            continue
        if previous is not None:
            for test in sorted(previous[0] - result[0]):
                print(f'           now pass  {test}')
            for test in sorted(result[0] - previous[0]):
                print(f'           now fail  {test}')
        previous = result
    return status


def main(argv):
    """`revision.py <suite folder> <commit>|<from>..<to> [pytest options]`, as a suite's run.sh rev calls it."""
    if len(argv) < 2:
        raise SystemExit(USAGE)
    suite = pathlib.Path(argv[0]).resolve()
    spec, options = argv[1], argv[2:]
    chosen = commits(spec, suite.parent)
    if '..' in spec:
        return series(suite, chosen, options)
    target = prepare(chosen[0], suite)
    if target is None:
        raise SystemExit(f'rev: {spec} has no {suite.parent.relative_to(framework.NEPTUNE)}')
    return run(target, options)


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
