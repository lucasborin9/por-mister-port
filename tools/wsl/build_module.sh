# build_module.sh: the PoR module (/src/por_module.so) in the por-mister-build container; its glue report is
# /src/pormod-work/glue.txt
docker start por-mister-build >/dev/null
docker exec -e MODULE_CFLAGS="${MODULE_CFLAGS:-}" por-mister-build bash /port/tools/por_module/build_module.sh /src/nitrosdk-pc /src/ntrtwl-NitroSDK /src/pormod-work /src/por_module.so 2>&1 | grep -E "error|FAILED|summary|stubs|Traceback|extra_patches|extra names|SystemExit|built" | sort | uniq -c | sort -rn | cut -c1-300 | head -30
