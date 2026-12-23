# build_host.sh: the host for armhf (/src/nsp-armhf) in the por-mister-build container
docker start por-mister-build >/dev/null
docker exec -e SDL3_FLAGS="-L/src/armhf-prefix/lib -lSDL3" por-mister-build bash /port/tools/nsp_mister/build_host.sh /src/nitrosdk-pc /src/nsp-armhf /src/nsp-work clang-20 --target=arm-linux-gnueabihf --gcc-toolchain=/usr -mcpu=cortex-a9 -mfpu=neon -mfloat-abi=hard -fuse-ld=lld-20 -no-pie -Wl,--image-base=0x20000000 -I/src/armhf-prefix/include 2>&1 | grep -E "error|warning|built"
