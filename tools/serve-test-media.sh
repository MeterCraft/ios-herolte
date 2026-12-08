#!/bin/sh
# Serve media/ over HTTP so Safari on the S7 can play the tracks and show the
# photos.  Kept as a thin wrapper around tools/serve_media.py, which answers
# Range requests (iOS Safari needs them for <audio>) and sets the right MIME
# types.  Run on the PC; keep it running while testing.
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
exec python3 "$here/tools/serve_media.py" "$@"
