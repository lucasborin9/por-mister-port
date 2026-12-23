#!/usr/bin/env bash
# One-time: install Docker in WSL for the MiSTer (armhf, Debian bullseye) cross-build.
# Run inside WSL: sudo bash "<project>/scripts/wsl/install_docker.sh"
# Afterwards close the WSL terminal, run `wsl --shutdown` in Windows, and reopen WSL
# so the docker group membership applies.
set -euo pipefail

apt-get update
apt-get install -y docker.io
systemctl enable --now docker
usermod -aG docker "${SUDO_USER:-$USER}"
docker --version
echo "OK. Now run 'wsl --shutdown' from Windows, then reopen WSL."
