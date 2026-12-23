cd "$(dirname "$0")/../.."
(cd ~/dos-mister/src/nitrosdk-pc && git diff) > patches/nitrosdk-pc-dos.patch
grep '^diff --git' patches/nitrosdk-pc-dos.patch | wc -l
bash scripts/docker/package_dos_native.sh > /tmp/pk 2>&1; echo "package exit $?"; grep -E "error|built" /tmp/pk; tail -9 /tmp/pk
sh -n dist/dos-native/run_dos.sh && echo script ok
