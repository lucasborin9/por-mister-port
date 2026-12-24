#!/usr/bin/env bash
# make_release.sh: the release zip from the package, dist/por-mister-port-<version>.zip, holding por-native/ and
# Scripts/por_setup.sh as they go on the SD card. Run in WSL after scripts/docker/package_por_native.sh.
set -euo pipefail
PORT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$PORT/dist"
[ -f por-native/VERSION ] && [ -f Scripts/por_setup.sh ] || { echo "Package first"; exit 1; }
V="$(cat por-native/VERSION)"
case "$V" in *dirty*) echo "The package was built from uncommitted changes ($V)"; exit 1 ;; esac
# Run logs and settings from tests never go in
[ -z "$(ls por-native | grep -E '^(logs|config|state|settings.txt|por-[0-9].*|.*\.(nds|sav|dsv|log|inputs|frames|profile|driver))$' || true)" ] || { echo "dist/por-native has run files"; exit 1; }
cp "$PORT/README.md" por-native/README.md
ZIP="por-mister-port-$V.zip"
rm -f "$ZIP"
python3 - "$ZIP" <<'PY'
import os, sys, zipfile
with zipfile.ZipFile(sys.argv[1], 'w', zipfile.ZIP_DEFLATED) as z:
    for top in ('por-native', 'Scripts'):
        for d, _, files in os.walk(top):
            for f in sorted(files):
                p = os.path.join(d, f)
                i = zipfile.ZipInfo.from_file(p, p)
                # Executable scripts and binaries keep their mode
                i.external_attr = (0o755 if os.access(p, os.X_OK) and not f.endswith(('.png', '.md', '.txt', '.ips')) else 0o644) << 16
                with open(p, 'rb') as fh:
                    z.writestr(i, fh.read(), zipfile.ZIP_DEFLATED)
PY
ls -la "$ZIP"; python3 -c "import zipfile,sys; [print(n) for n in zipfile.ZipFile(sys.argv[1]).namelist()]" "$ZIP"
