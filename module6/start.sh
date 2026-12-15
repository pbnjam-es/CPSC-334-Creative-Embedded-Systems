#!/bin/bash
# Start everything: SuperCollider (sound) + transit_music.py (schedule, LEDs, pads).
# Run by hand over SSH, or let the systemd service run it at boot.
cd "$(dirname "$0")"
pkill -f "sclang sounds.scd" 2>/dev/null; pkill scsynth 2>/dev/null; pkill -f transit_music.py 2>/dev/null
rm -f /tmp/sounds_ready
sleep 1
QT_QPA_PLATFORM=offscreen pw-jack sclang sounds.scd > /tmp/sc.log 2>&1 &
SC_PID=$!
trap 'kill $SC_PID 2>/dev/null; pkill scsynth 2>/dev/null' EXIT
python3 -u transit_music.py "$@"