#!/bin/bash
set -eu
cd "$(dirname "$0")"
base="$HOME/.local/share/codex-overlay"
py="${PYTHON:-python3}"
"$py" -c 'import sys; assert sys.version_info >= (3,10), "Python 3.10+ required"'
case "$(uname)" in
  Darwin)
    target="$HOME/Library/LaunchAgents/local.codex-overlay.plist"
    ;;
  Linux)
    if [ "${XDG_SESSION_TYPE:-}" = wayland ] || [ -n "${WAYLAND_DISPLAY:-}" ] || [ -z "${DISPLAY:-}" ]; then
      echo "Run the installer in an X11 desktop session." >&2
      exit 1
    fi
    "$py" -c 'import gi; gi.require_version("Atspi","2.0"); from gi.repository import Atspi'
    target="${XDG_CONFIG_HOME:-$HOME/.config}/autostart/codex-overlay.desktop"
    ;;
  *) exit 1 ;;
esac
if [ -e "$target" ] || [ -e "$base/portable" ]; then
  echo "Codex Overlay is already installed. No files replaced." >&2
  exit 1
fi
mkdir -p "$base" "$(dirname "$target")"
"$py" -m venv --system-site-packages "$base/venv"
python="$base/venv/bin/python"
"$python" -m pip install -r portable/requirements.txt
"$python" -m unittest discover -s tests
"$python" tests/ui.py
cp -R portable "$base/"
"$python" - "$target" "$base/portable/overlay.py" <<'PY'
import os
import plistlib
import sys
from pathlib import Path
target, script = sys.argv[1:]
args = [sys.executable, script]
if sys.platform == "darwin":
    with open(target, "xb") as f:
        plistlib.dump({"Label": "local.codex-overlay", "ProgramArguments": args,
                       "RunAtLoad": True, "ProcessType": "Background"}, f)
else:
    def quote(arg):
        if any(c in arg for c in '\n\r'):
            raise ValueError("Invalid path")
        for c in ('\\', '"', '$', chr(96)):
            arg = arg.replace(c, '\\' + c)
        return '"' + arg.replace('\\', '\\\\').replace('%', '%%') + '"'
    with open(target, "x") as f:
        f.write("[Desktop Entry]\nType=Application\nName=Codex Overlay\nExec=" +
                " ".join(map(quote, args)) + "\nTerminal=false\n")
PY
if [ "$(uname)" = Darwin ]; then
  launchctl bootstrap "gui/$(id -u)" "$target"
else
  nohup "$python" "$base/portable/overlay.py" </dev/null >/dev/null 2>&1 &
  pid=$!
  sleep 2
  kill -0 "$pid"
fi
echo "Installed Codex Overlay in $base"
