#!/usr/bin/env python3
"""Write a .synthmodule as a C array for the firmware to load from flash."""
import sys

src, dst = sys.argv[1], sys.argv[2]
data = open(src, "rb").read()
with open(dst, "w") as out:
    out.write("/* Generated from %s. */\n" % src)
    out.write("#include <stddef.h>\n")
    out.write("const unsigned char ts_module_image[] = {\n")
    for i in range(0, len(data), 12):
        out.write("    " + ", ".join("0x%02x" % b for b in data[i:i + 12]) + ",\n")
    out.write("};\n")
    out.write("const size_t ts_module_image_len = %d;\n" % len(data))
