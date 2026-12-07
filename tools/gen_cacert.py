#!/usr/bin/env python3
"""Convert a PEM CA bundle into a C header array for libcurl CURLOPT_CAINFO_BLOB."""
import os
import sys


def main() -> int:
    if len(sys.argv) != 3:
        print("Usage: gen_cacert.py <input.pem> <output.h>", file=sys.stderr)
        return 1

    src, dst = sys.argv[1], sys.argv[2]
    if not os.path.exists(src):
        print(f"Error: {src} not found", file=sys.stderr)
        return 1

    with open(src, "rb") as f:
        data = f.read()

    os.makedirs(os.path.dirname(os.path.abspath(dst)), exist_ok=True)
    with open(dst, "w", encoding="ascii") as out:
        out.write("/* Auto-generated Mozilla CA bundle for PS5 libcurl */\n")
        out.write("#ifndef ASSETS_CACERT_PEM_H\n")
        out.write("#define ASSETS_CACERT_PEM_H\n\n")
        out.write("static const unsigned char assets_cacert_pem[] = {\n")
        for i in range(0, len(data), 16):
            chunk = data[i : i + 16]
            line = ", ".join(f"0x{b:02x}" for b in chunk)
            out.write(f"    {line},\n")
        out.write("    0x00\n};\n\n")
        out.write(f"static const unsigned int assets_cacert_pem_len = {len(data)};\n\n")
        out.write("#endif /* ASSETS_CACERT_PEM_H */\n")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
