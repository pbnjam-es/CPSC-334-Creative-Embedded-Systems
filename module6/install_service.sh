#!/bin/bash
# Make the board start by itself when the Pi powers on (no screen, no login needed).
set -e
DIR="$(cd "$(dirname "$0")" && pwd)"
mkdir -p ~/.config/systemd/user
cat > ~/.config/systemd/user/transit.service <<UNIT
[Unit]
Description=New Haven, Played (transit music board)
After=pipewire.service wireplumber.service

[Service]
WorkingDirectory=$DIR
ExecStartPre=/bin/sleep 5
ExecStart=/bin/bash $DIR/start.sh
Restart=on-failure
RestartSec=5

[Install]
WantedBy=default.target
UNIT
loginctl enable-linger "$USER"          # run user services (and PipeWire) without logging in
systemctl --user daemon-reload
systemctl --user enable transit.service
echo "Installed. Start now:  systemctl --user start transit"
echo "Watch it:              journalctl --user -u transit -f"
echo "Stop / disable:        systemctl --user stop transit / systemctl --user disable transit"