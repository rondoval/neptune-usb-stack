#!/bin/sh
# bootkeyboard test suite (README.md). No Amiga needed.
#
#   run.sh host [pytest options]        unit, property and the code gates
#   run.sh rev <commit> [options]       the host tier on the class as it was at a commit, with today's tests
#   run.sh rev <from>..<to> [options]   at <from> and each commit after it, listing what each makes pass or fail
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
        exec "$venv/bin/python" -m pytest unit property "$@"
        ;;
    rev)
        exec "$venv/bin/python" "$here/../../../neptune_class/clstest/revision.py" "$here" "$@"
        ;;
    *)
        echo "usage: run.sh host [pytest options] | run.sh rev <commit>|<from>..<to> [pytest options]" >&2
        exit 20
        ;;
esac
