#!/usr/bin/env bash
# Packages needed for the Phase 1 x86-64 Linux build of the recomp.
# Run inside WSL (Ubuntu) with: sudo bash scripts/wsl/install_deps.sh
set -euo pipefail

apt-get update
apt-get install -y \
  cmake ninja-build clang \
  libsdl3-dev \
  python3 python3-venv \
  libvulkan-dev mesa-vulkan-drivers \
  pkg-config git
