#!/usr/bin/env python3
import pathlib, subprocess, sys, tempfile
root=pathlib.Path(__file__).resolve().parent
exe=str(pathlib.Path(sys.argv[1]).resolve())
def run(mode,path,*args,ok=True):
    p=subprocess.run([exe,mode,str(path),*args],capture_output=True,text=True,timeout=60)
    assert (p.returncode==0)==ok,(mode,p.stdout,p.stderr)
    return p
for mode in ("--run","--native","--bytecode","--interpret"):
    out=run(mode,root/"semantic141.exa").stdout
    for value in ("exact","zero","packed","sameTerm","encoded","result","reverseTerm","value","raw","total","choice","slept","pickedTerm","ct","st","matrix","convolved","found","ordinary"):
        assert "expect "+value+" passed" in out,(mode,value,out)
    print("PASS: 1.4.1 semantic example",mode)
with tempfile.TemporaryDirectory() as tmp:
    d=pathlib.Path(tmp)
    def write(name,source):
        path=d/name;path.write_text(source);return path
    cap=("--allow-files",tmp)
    run("--run",write("save.exa",'intrinsics on\nrule Twice($x) => Compute(mul,$x,I64.2)\nsaveimage "typed.exi"\n'),*cap)
    out=run("--run",write("sandbox.exa",'slot input = Twice(I64.21)\nsandboxrun "typed.exi" @input into result\nexpect result == I64.42\nloadimage "typed.exi" mode\nresolve result = Twice(I64.2)\nexpect result == I64.4\n'),*cap)
    assert "expect result passed" in out.stdout
    print("PASS: typed image mode, slot input and explicit mode restoration")
    write("legacy.exi","EXA-IR-1 0\n")
    out=run("--run",write("legacy.exa",'intrinsics on\nsandboxrun "legacy.exi" Compute(add,I64.2,I64.3) into result\nexpect result == Compute(add,I64.2,I64.3)\n'),*cap)
    assert "expect result passed" in out.stdout
    print("PASS: legacy rule images retain intrinsic-off semantics")
    out=run("--run",write("rebase.exa",'intrinsics on\nrule Check(A) => B1.true\nsearch s = A until A constraint\nsearchpump s 1\nintrinsics off\nsearchrebase s A\nsearchpump s 1\n'),*cap)
    assert "search found" in out.stdout and "search exhausted" in out.stdout
    print("PASS: search rebase invalidates intrinsic-mode-dependent memo")

    out=run("--run",write("rank.exa","intrinsics on\nrule Rank(Tree($a,$b)) => I64.0\nrule Rank(Item($n)) => Compute(add,$n,I64.0)\nsearch s = Tree(Item(I64.9),Item(I64.2)) until Item($n) priority\nsearchpump s 10\nsearchget s into result\nexpect result == Item(I64.2)\n"))
    assert "expect result passed" in out.stdout
    print("PASS: typed Rank normalizes result and orders candidates")
