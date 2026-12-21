#!/bin/sh
# usbaudio2 test suite, one entry point per tier (test-strategy §12).
#
#   run.sh host [pytest options]        unit, property, golden, fuzz, scenario, sim and the code gates; no Amiga
#   run.sh host --full                  the same with the long runs
#   run.sh host --coverage              with the coverage build, reported per file against the gates
#   run.sh rev <commit> [options]       the host tier on the class as it was at a commit, with today's tests
#   run.sh rev <from>..<to> [options]   at <from> and each commit after it, listing what each makes pass or fail
#   run.sh hw --tier smoke [--server amiga-cm4]   on the Amiga, after the user agreed to the round
#   run.sh hw --tier perf [--update-baselines]      the CPU a stream takes, against (or seeding) baselines.json
#   run.sh hw --tier full                           the fixes forced (implicit feedback on the UMC204HD)
#   run.sh hw --tier loopback [--cables 1]          the signal tests, after the user said the cables are in
#
# The first run creates tests/.venv from requirements.txt.
set -e
here=$(cd "$(dirname "$0")" && pwd)
venv="$here/.venv"
if [ ! -x "$venv/bin/python" ]; then
    python3 -m venv "$venv"
    "$venv/bin/pip" install -q -r "$here/requirements.txt"
fi
tier=${1:-host}
[ $# -gt 0 ] && shift
cd "$here"
case "$tier" in
    host)
        while [ "$1" = "--full" ] || [ "$1" = "--coverage" ]; do
            [ "$1" = "--full" ] && export UAC_FULL=1
            [ "$1" = "--coverage" ] && export UAC_COVERAGE=1
            shift
        done
        exec "$venv/bin/python" -m pytest unit property golden fuzz scenario sim "$@"
        ;;
    hw)
        [ "$1" = "--tier" ] || { echo "usage: run.sh hw --tier <smoke|full|loopback|perf|soak|hands> [pytest options]" >&2; exit 20; }
        tier_name=$2
        shift 2
        export UAC_HW=1
        exec "$venv/bin/python" -m pytest hw -m "$tier_name" "$@"
        ;;
    rev)
        exec "$venv/bin/python" "$here/../../../neptune_class/clstest/revision.py" "$here" "$@"
        ;;
    *)
        echo "usage: run.sh host [--full] [--coverage] [pytest options] | run.sh rev <commit>|<from>..<to> [pytest options] | run.sh hw --tier <smoke|full|loopback|perf|soak|hands>" >&2
        exit 20
        ;;
esac
