#!/usr/bin/env python3
"""Integration checks for source CLI, offline native/WASM, and host capabilities.
Usage: python integration091.py ./exa [--skip-external]
Requires g++, gcc and node for offline/adapter tests (Linux).
"""
import argparse
import pathlib
import socket
import subprocess
import tempfile
import threading

HERE = pathlib.Path(__file__).resolve().parent

def main():
    p = argparse.ArgumentParser()
    p.add_argument("exe")
    p.add_argument("--skip-external", action="store_true")
    args = p.parse_args()
    exe = str(pathlib.Path(args.exe).resolve())
    def cli(path, mode="--run", *opts, fail=False):
        proc = subprocess.run([exe, mode, str(path), *opts], text=True, capture_output=True, timeout=60)
        if fail:
            assert proc.returncode != 0, proc.stdout
            return proc.stderr
        assert proc.returncode == 0, proc.stderr
        return proc.stdout
    for mode in ("--run","--native","--bytecode","--interpret"):
        for name in ("examples","scheduler","concurrency","parallel","batch","adaptive","feature09","feature091"):
            out = cli(HERE / f"{name}.exa", mode)
            if name == "feature091":
                for expected in ("Box(End(A))","Same(A)","Different(A, B)","audit confirmed 1","Int(42)","50500.000000","Result","buffer bytes=3"):
                    assert expected in out, (mode,expected,out)
            print(f"PASS: {mode} {name}.exa")
    with tempfile.TemporaryDirectory() as temp:
        root=pathlib.Path(temp)
        opts=("--allow-files",temp)
        def script(name,text):
            path=root/name;path.write_text(text,encoding="utf-8");return path
        script("module.exa","module M\nexport Public\nprivate Secret\nrule Public($x) => Secret($x)\nrule Secret($x) => $x\n")
        good=script("good.exa",'import "module.exa"\nrun M.Public(Value)\n')
        assert cli(good).strip()=="Value"
        denied=script("denied.exa",'import "module.exa"\nrun M.Secret(Value)\n')
        assert "private module symbol" in cli(denied,fail=True)
        print("PASS: module export and private-symbol rejection")
        cyclic=script("cycle.exa",'import "cycle.exa"\n')
        assert "cyclic import" in cli(cyclic,fail=True)
        print("PASS: cyclic import rejection")
        rules="rule Pair($x,$y) when $x == $y => Same($x)\nrule Pair($x,$y) => Diff($x,$y)\nrule Start($x) => Box(Pair($x,$x))\n"
        target=script("targets.exa", rules+'emitcpp "program.cpp"\nemitwasm "program.wasm"\nemitgpu mul "field.wgsl"\n')
        cli(target,"--run",*opts)
        assert (root/"program.wasm").read_bytes()[:8]==b"\0asm\x01\0\0\0"
        assert "@compute" in (root/"field.wgsl").read_text()
        print("PASS: offline target generation")
        assert "file capability denied" in cli(target,fail=True)
        print("PASS: offline target write requires capability")
        if args.skip_external:
            return
        subprocess.run(["g++","-std=c++17","-O3",str(root/"program.cpp"),"-o",str(root/"program")],check=True,timeout=60)
        for term in ("Start(X)","Pair(X,Y)","Pair(F(X),F(X))","Other(A)"):
            ref=cli(script("reference.exa",rules+"run "+term+"\n"),"--interpret").strip()
            direct=subprocess.check_output([str(root/"program"),term],text=True,timeout=15).strip()
            wasm=subprocess.check_output(["node",str(HERE/"wasm_host.js"),str(root/"program.wasm"),term],text=True,timeout=15).strip()
            assert direct==wasm==ref,(direct,wasm,ref)
        print("PASS: standalone native AOT/WebAssembly match structural interpreter")
        source=script("plugin.c", "#include <stdint.h>\n#include <stddef.h>\nint exa_adapter_call(const uint8_t* in,size_t n,uint8_t* out,size_t* size){if(*size<n)return 1;for(size_t i=0;i<n;i++)out[i]=in[i]^0x20;*size=n;return 0;}\n")
        lib=root/"plugin.so"
        subprocess.run(["gcc","-shared","-fPIC",str(source),"-o",str(lib)],check=True,timeout=60)
        host=script("host.exa",'data raw = buffer "ABC"\nasynccall job toggle raw\nhostwait job converted\nasyncwrite write converted "out.bin"\nhostwait write unused\nasyncread read "out.bin"\nhostwait read recovered\nfilesave recovered "again.bin"\n')
        cli(host,"--run",*opts,"--adapter","toggle",str(lib))
        assert (root/"again.bin").read_bytes()==b"abc"
        print("PASS: dynamic C ABI and async file round trip")
        net=script("network.exa",'data raw = buffer "abc"\nasyncnetwork net raw\nhostwait net output\nfilesave output "net.bin"\n')
        assert "loopback capability denied" in cli(net,fail=True)
        with socket.socket() as sock:
            sock.bind(("127.0.0.1",0));sock.listen();sock.settimeout(10)
            def serve():
                conn,_=sock.accept()
                with conn:
                    parts=[]
                    while True:
                        data=conn.recv(8192)
                        if not data: break
                        parts.append(data)
                    conn.sendall(b"".join(parts)[::-1])
            thread=threading.Thread(target=serve,daemon=True)
            thread.start()
            cli(net,"--run",*opts,"--allow-loopback",str(sock.getsockname()[1]))
            thread.join(10)
            assert not thread.is_alive()
        assert (root/"net.bin").read_bytes()==b"cba"
        print("PASS: capability-gated asynchronous TCP round trip")

if __name__=="__main__":
    main()
