docker start dos-mister-build >/dev/null
docker exec dos-mister-build bash /port/tools/dos_module/build_module.sh /src/nitrosdk-pc /src/ntrtwl-NitroSDK /src/dosmod-work /src/dos_module.so 2>&1 | grep -E "error|FAILED|summary|stubs|Traceback|extra_patches|SystemExit" | sort | uniq -c | sort -rn | cut -c1-200 | head -30
