#!/usr/bin/env python3
"""Disassemble EXA tracecode hex output with an installed GNU objdump.
Usage: python native_disasm.py HEX_FILE [--arch x64|arm64] [--objdump PATH]
The byte stream is for inspection only: helper pointers are process-local.
"""
import argparse,pathlib,subprocess,tempfile
p=argparse.ArgumentParser()
p.add_argument("hex_file");p.add_argument("--arch",choices=("x64","arm64"),default="x64");p.add_argument("--objdump",default="objdump")
a=p.parse_args()
code=bytes.fromhex(pathlib.Path(a.hex_file).read_text())
if not code or len(code)>1000000:raise SystemExit("invalid code size")
with tempfile.TemporaryDirectory() as temp:
    path=pathlib.Path(temp)/"trace.bin";path.write_bytes(code)
    subprocess.run([a.objdump,"-D","-b","binary","-m","i386:x86-64" if a.arch=="x64" else "aarch64",str(path)],check=True)
