#!/usr/bin/env python3
"""Linux/native integration checks for the v0.9.2 feature additions."""
import pathlib,sys,subprocess,tempfile
ROOT=pathlib.Path(__file__).resolve().parent
EXE=str(pathlib.Path(sys.argv[1]).resolve())
def run(path,mode="--run",*opts):
    p=subprocess.run([EXE,mode,str(path),*opts],capture_output=True,text=True,timeout=60)
    assert p.returncode==0,p.stderr
    return p.stdout
subprocess.run([sys.executable,str(ROOT/"integration091.py"),EXE],check=True)
for mode in ("--run","--native","--bytecode","--interpret"):
    out=run(ROOT/"feature092.exa",mode)
    for expected in ("Selected","Rejected","I64.42","F64.5","Middle(A)","Middle(B)","End(A)","End(B)","Hit(A)","buffer bytes=48"):
        assert expected in out,(mode,expected,out)
    print("PASS: feature092",mode,flush=True)
with tempfile.TemporaryDirectory() as tmp:
    d=pathlib.Path(tmp)
    def write(name,src):
        p=d/name;p.write_text(src,encoding="utf-8");return p
    cap=("--allow-files",tmp)
    src=write("typed.exa","intrinsics on\nrule Twice($x) => Compute(mul,$x,I64.2)\nrule Exact(F64.1.0) => Hit\nemitcpp \"typed.cpp\"\nemitwasm \"typed.wasm\"\n")
    run(src,"--run",*cap)
    subprocess.run(["g++","-std=c++17","-O2",str(d/"typed.cpp"),"-o",str(d/"typed")],check=True,timeout=60)
    for term in ("Twice(I64.21)","Compute(add,Int(22),Int(20))","Compute(mul,F64.2.5,F64.2)","Compute(lt,I64.2,I64.3)","Compute(ge,I64.3,I64.3)","Compute(ne,Float(2),Float(3))","Gate(Compute(gt,I64.3,I64.1),Twice(I64.21),Compute(div,I64.1,I64.0))","Gate(Bool(false),Compute(div,Int(1),Int(0)),Int(42))","F64.1e-10","F64.5e-324","I64.00042","Compute(add,F64.0.1,F64.0.2)","Compute(sub,Float(0.3),Float(0.2))","Exact(F64.1)"):
        ref=run(write("ref.exa","intrinsics on\nrule Twice($x) => Compute(mul,$x,I64.2)\nrule Exact(F64.1.0) => Hit\nrun "+term+"\n"),"--interpret").strip()
        cpp=subprocess.check_output([str(d/"typed"),term],text=True).strip()
        wasm=subprocess.check_output(["node",str(ROOT/"wasm_host.js"),str(d/"typed.wasm"),term],text=True).strip()
        assert ref==cpp==wasm,(ref,cpp,wasm)
    for invalid in ("I64.1(A)","F64.1e-9999","B1.nope","Compute(add,Int(0x1),Int(2))"):
        for argv in ([str(d/"typed"),invalid],["node",str(ROOT/"wasm_host.js"),str(d/"typed.wasm"),invalid]):
            failed=subprocess.run(argv,capture_output=True,text=True,timeout=10)
            assert failed.returncode!=0,(argv,failed.stdout)
    print("PASS: typed C++/WASM offline execution matches reference",flush=True)
    script="rule Work($x) => Box($x)\nsaveimage \"sandbox.exi\"\n"
    run(write("save.exa",script),"--run",*cap)
    result=run(write("sandbox.exa",'sandboxrun "sandbox.exi" Work(X) into result\nshow result\nrun Work(X)\n'),"--run",*cap)
    assert result=="Box(X)\nWork(X)\n",result
    print("PASS: isolated rule-image sandbox does not install rules globally",flush=True)
    body='data raw = buffer "abc"\nclock time\nasynccall job reverse raw\nhostwait job result\ndatashow time\nfilesave result "result.bin"\n'
    record=run(write("record.exa","taperecord\n"+body+'tapesave "tape.exa"\n'),"--run",*cap)
    replay=run(write("replay.exa",'tapeload "tape.exa"\n'+body+"tapeverify\n"),"--run",*cap)
    assert replay==record+"tape complete\n" and (d/"result.bin").read_bytes()==b"cba",(record,replay)
    print("PASS: clock and asynchronous host-result tape round trip",flush=True)
    run(write("gpu.exa",'rule Pair($x,$x) => Same($x)\nslot root = Pair(A,A)\nemitgpurules "rules.wgsl"\ngpuarena "arena.bin"\ngpuroot root\n'),"--run",*cap)
    assert "fn r0" in (d/"rules.wgsl").read_text() and len((d/"arena.bin").read_bytes())%20==0
    print("PASS: structural GPU shader and arena export",flush=True)
subprocess.run(["node","-e",r"""
const adapter=require(process.argv[1]);
const prefix="0061736d0100000001060160017e017e03020100070d01097472616e73666f726d0000";
(async()=>{
const add=Buffer.from(prefix+"0a09010700200042017c0b","hex");
if(await adapter(add,41n)!==42n)throw Error("scalar adapter");
console.log("PASS: isolated foreign WASM scalar adapter");
const loop=Buffer.from(prefix+"0a0b01090003400c000b20000b","hex");
let timeout=false;try{await adapter(loop,0n,100)}catch(e){timeout=e.message.includes("deadline");}
if(!timeout)throw Error("expected deadline");
console.log("PASS: foreign WASM adapter deadline terminates loop");
})().catch(e=>{console.error(e);process.exitCode=1});
""",str(ROOT/"sandbox_wasm.js")],check=True)
with tempfile.TemporaryDirectory() as tmp:
    d=pathlib.Path(tmp)
    script=d/"trace.exa";script.write_text("rule Start($x) => Middle($x)\nrule Middle($x) => End($x)\ntracecode Start(A)\n")
    code=run(script,"--native")
    if code.strip()!="no native trace":
        path=d/"trace.hex";path.write_text(code)
        dis=subprocess.check_output([sys.executable,str(ROOT/"native_disasm.py"),str(path)],text=True)
        assert "Disassembly" in dis
        print("PASS: x64 emitted machine-code disassembly")
