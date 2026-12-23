#!/usr/bin/env python3
"""Copy a source tree, emptying Metrowerks inline assembly so that clang can compile the C around it (M1b).

`asm <type> name(...) { ... }` functions keep their head with an empty body (returning 0 when not void), and
`asm { ... }` blocks inside functions are removed. Only .c and .h files are rewritten; the rest is copied.

    python3 -I tools/decomp/strip_mwasm.py <source tree> <out tree>
"""
import os
import re
import shutil
import sys

ASM_FUNC_RE = re.compile(r"\basm\s+((?:[A-Za-z_]\w*[\s\*]+)+?)([A-Za-z_]\w*)\s*\(([^;{}]*)\)\s*\{")
ASM_BLOCK_RE = re.compile(r"\basm\s*\{")
ASM_STMT_RE = re.compile(r"\basm\s*(?:volatile\s*)?\(")


def matching_brace(text, start):
    depth = 0
    for i in range(start, len(text)):
        c = text[i]
        if c == "{":
            depth += 1
        elif c == "}":
            depth -= 1
            if depth == 0:
                return i
    return len(text) - 1


def strip(text):
    out = []
    pos = 0
    while True:
        m = ASM_FUNC_RE.search(text, pos)
        b = ASM_BLOCK_RE.search(text, pos)
        candidates = [x for x in (m, b) if x]
        if not candidates:
            break
        first = min(candidates, key=lambda x: x.start())
        brace = text.index("{", first.start())
        end = matching_brace(text, brace)
        out.append(text[pos:first.start()])
        if first is m:
            ret = m.group(1).strip()
            body = "{ }" if re.fullmatch(r"(static\s+)?(inline\s+)?void", ret) else "{ return 0; }"
            out.append(f"{ret} {m.group(2)}({m.group(3)}) {body}")
        out.append("\n" * text[first.start():end + 1].count("\n"))
        pos = end + 1
    out.append(text[pos:])
    text = "".join(out)
    # asm("...") statements
    res = []
    pos = 0
    for m in ASM_STMT_RE.finditer(text):
        if m.start() < pos:
            continue
        depth, i = 0, m.end() - 1
        while i < len(text):
            if text[i] == "(":
                depth += 1
            elif text[i] == ")":
                depth -= 1
                if depth == 0:
                    break
            i += 1
        res.append(text[pos:m.start()])
        res.append("(void)0")
        pos = i + 1
    res.append(text[pos:])
    return "".join(res)


def main():
    src, dst = sys.argv[1], sys.argv[2]
    for d, _, files in os.walk(src):
        if "/.git" in d:
            continue
        rel = os.path.relpath(d, src)
        os.makedirs(os.path.join(dst, rel), exist_ok=True)
        for fn in files:
            s, t = os.path.join(d, fn), os.path.join(dst, rel, fn)
            if fn.endswith((".c", ".h")):
                with open(s, errors="replace") as f:
                    text = f.read()
                with open(t, "w") as f:
                    f.write(strip(text) if "asm" in text else text)
            else:
                shutil.copyfile(s, t)


if __name__ == "__main__":
    main()
