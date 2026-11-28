#!/usr/bin/env bash
# Non-destructive dependency installer. Run ON the Raspberry Pi after copying gateway/.
set -euo pipefail
cd "$(dirname "$0")/.."
echo 'Checking local environment; no SSH accounts or Wi-Fi profiles will be changed.'
sudo apt update
sudo apt install -y mosquitto-clients python3-venv sqlite3
python3 -m venv .venv
.venv/bin/python -m pip install -r requirements.txt
mkdir -p data "$HOME/.config/elephant-gateway"
chmod 700 "$HOME/.config/elephant-gateway"
echo 'Dependencies installed. Now configure MQTT password and service manually per README.md.'
