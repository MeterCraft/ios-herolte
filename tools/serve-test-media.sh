#!/bin/sh
# Serve media/ over HTTP so Safari on the S7 can play the tracks and show the
# photos. Run on the PC; keep it running while testing.
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
port=${PORT:-8080}
ip=$(hostname -I 2>/dev/null | awk '{print $1}')
printf 'Open on the S7: http://%s:%s/\n' "${ip:-<PC-IP>}" "$port"
printf 'Serving %s (Ctrl-C to stop)\n' "$here/media"
exec python3 -m http.server "$port" --bind 0.0.0.0 --directory "$here/media"
