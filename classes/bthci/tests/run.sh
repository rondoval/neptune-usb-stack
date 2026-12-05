#!/bin/sh
# bthci test suite (README.md). No Amiga needed: the hardware side is Harald's (its HciTest rig drives a unit).
#
#   run.sh host [pytest options]        unit, property, the m68k leg and the code gates
#   run.sh host --coverage              with the coverage build, reported per file against the gates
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
        if [ "$1" = "--coverage" ]; then
            export BTHCI_COVERAGE=1
            shift
        fi
        exec "$venv/bin/python" -m pytest unit property m68k "$@"
        ;;
    *)
        echo "usage: run.sh host [--coverage] [pytest options]" >&2
        exit 20
        ;;
esac
