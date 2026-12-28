#!/usr/bin/env python3
"""Generate page_data.h (gzip C array) from page.html.

Deterministic: mtime=0 and fixed level so repeated builds are reproducible.
"""
import gzip
import sys

def main():
    src, dst = sys.argv[1], sys.argv[2]
    raw = open(src, "rb").read()
    gz = gzip.compress(raw, compresslevel=9, mtime=0)
    with open(dst, "w") as f:
        f.write("/* Auto-generated from src/skd848/page.html (gzip) - SKD848 recovery page. */\n")
        f.write("#define PAGE_HTML_GZ_LEN %d\n" % len(gz))
        f.write("static const unsigned char page_html_gz[] = {\n")
        for i in range(0, len(gz), 12):
            f.write("\t" + ", ".join("0x%02x" % b for b in gz[i:i + 12]) + ",\n")
        f.write("};\n")

if __name__ == "__main__":
    main()
