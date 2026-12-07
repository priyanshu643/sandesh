#!/bin/sh
# Builds Sandesh and installs it on the iPhone plugged into this computer.
# Run it again every 7 days (a free Apple ID's apps stop opening after that).
set -e
cd "$(dirname "$0")"
PATH="$HOME/.local/bin:$PWD/bin:$PATH" exec xtool dev run
