#!/usr/bin/env bash
# Create (or reuse) the Debian 11 bullseye build container for MiSTer armhf builds.
# Same toolchain choice as kimchiman52/3s-mister-arm, validated on MiSTer:
#   clang-20 (apt.llvm.org bullseye) targeting arm-linux-gnueabihf,
#   bullseye armhf glibc 2.31 + libstdc++ 10, cmake from bullseye-backports.
# Run inside WSL: bash scripts/docker/setup_build_container.sh
set -euo pipefail

NAME="${POR_BUILD_CONTAINER:-por-mister-build}"
SRC="${POR_SRC:-$HOME/por-mister/src}"
# Sources shared with the Dawn of Sorrow port (ntrtwl, Pinedra, SDL3, pokediamond, dsd): $SRC links into this
# folder, so it is mounted read-only at the same path for the links to resolve inside the container too
SHARED="${POR_SHARED_SRC:-$HOME/dos-mister/src}"
# A base image that already has the toolchain (for example a commit of the DoS container) skips the install
IMAGE="${POR_BUILD_IMAGE:-debian:11}"
PORT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
LLVM="${POR_LLVM_VERSION:-20}"

if docker ps -a --format '{{.Names}}' | grep -qx "$NAME"; then
  docker start "$NAME" >/dev/null
  echo "[container] reusing $NAME"
else
  docker run -d --name "$NAME" \
    -v "$SRC":/src -v "$PORT":/port -v "$SHARED":"$SHARED":ro -w /src \
    "$IMAGE" sleep infinity >/dev/null
  echo "[container] created $NAME"
fi

docker exec "$NAME" bash -lc "
set -euo pipefail
if command -v clang-$LLVM >/dev/null && [ -f /usr/arm-linux-gnueabihf/lib/libc.so.6 ]; then
  echo '[container] toolchain already installed'; exit 0
fi
cat >/etc/apt/sources.list <<'EOF'
deb http://archive.debian.org/debian bullseye main contrib non-free
deb http://archive.debian.org/debian-security bullseye-security main
deb http://archive.debian.org/debian bullseye-backports main contrib non-free
EOF
# Bullseye is end-of-life: everything lives on archive.debian.org now.
echo 'Acquire::Check-Valid-Until \"false\";' >/etc/apt/apt.conf.d/99archive
export DEBIAN_FRONTEND=noninteractive
dpkg --add-architecture armhf
apt-get update
apt-get install -y build-essential ca-certificates curl git gpg pkg-config rsync python3 ninja-build \
  gcc-arm-linux-gnueabihf binutils-arm-linux-gnueabihf libc6-dev-armhf-cross libstdc++-10-dev-armhf-cross \
  libasound2-dev:armhf zlib1g-dev:armhf
install -d /usr/share/keyrings
curl -fsSL https://apt.llvm.org/llvm-snapshot.gpg.key | gpg --dearmor --yes -o /usr/share/keyrings/apt.llvm.org.gpg
echo 'deb [signed-by=/usr/share/keyrings/apt.llvm.org.gpg] http://apt.llvm.org/bullseye/ llvm-toolchain-bullseye-$LLVM main' \
  >/etc/apt/sources.list.d/llvm.list
apt-get update
apt-get install -y -t bullseye-backports cmake
apt-get install -y clang-$LLVM lld-$LLVM
"
docker exec "$NAME" bash -lc "cmake --version | head -1; clang-$LLVM --version | head -1; ls /usr/arm-linux-gnueabihf/lib/libc.so.6"
