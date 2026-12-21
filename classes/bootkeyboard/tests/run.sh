#!/bin/sh
# bootkeyboard test suite (README.md). No Amiga needed.
#
#   run.sh host [pytest options]        unit, property and the code gates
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
    *)
        echo "usage: run.sh host [pytest options]" >&2
        exit 20
        ;;
esac
