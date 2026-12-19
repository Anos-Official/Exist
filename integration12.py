#!/usr/bin/env python3
"""Exercise structured source, compatibility, and the tutorial examples."""
import pathlib, re, subprocess, sys, tempfile
ROOT=pathlib.Path(__file__).resolve().parent
EXE=str(pathlib.Path(sys.argv[1]).resolve())
def run(mode,path,ok=True):
    result=subprocess.run([EXE,mode,str(path)],capture_output=True,text=True,timeout=60)
    assert (result.returncode==0)==ok,(mode,path,result.stderr,result.stdout)
    return result
for line in (ROOT/"CMakeLists.txt").read_text().splitlines():
    match=re.fullmatch(r'add_test\(NAME (\S+) COMMAND exa (.*)\)',line)
    if not match:continue
    args=match[2].replace('${CMAKE_CURRENT_SOURCE_DIR}',str(ROOT)).split()
    res=subprocess.run([EXE,*args],capture_output=True,text=True,timeout=60)
    assert res.returncode==0,(match[1],res.stderr)
    print("PASS:",match[1],flush=True)
for mode in ("--run","--native","--bytecode","--interpret"):
    result=run(mode,ROOT/"language.exa")
    for expected in ("expect result passed","expect savedResult passed","expect counter passed","expect first passed","restored size=50000 [Complete, Complete, Complete, ...]","Worker active=0"):
        assert expected in result.stdout,(mode,expected,result.stdout)
    if mode=="--run":
        assert "pipeline jobs=2 cached=1" in result.stdout,result.stdout
    print("PASS: structured language and automatic pipeline",mode,flush=True)
with tempfile.TemporaryDirectory() as tmp:
    root=pathlib.Path(tmp)
    # Each excerpt is executable. Their sequence mirrors the tutorial.
    examples=re.findall(r'```exa\n(.*?)```',(ROOT/"TUTORIAL.md").read_text(),re.S)
    source=root/"tutorial.exa";source.write_text("\n".join(examples))
    result=run("--run",source)
    for expected in ("Greeting(World)","Fruit","Other","I64.42","F64.4","expect counter passed","expect first passed","expect left passed","expect right passed","output size=3 [Done(A), Done(B), Done(C)]"):
        assert expected in result.stdout,(expected,result.stdout)
    print("PASS: all tutorial EXA examples executed together",flush=True)
    for text in (
        "program Bad { slot x = A;",
        "repeat 100001 { run A; }",
        "slot x = @missing",
        "rule A(@x) => B",
        "slot x = A\nexpect x == B",
        "slot x = A\nset missing = @x",
        "intrinsics on; run Gate(I64.2,A,B)",
        "until A is B within 2 { slot x = A; }",
        "route A is A { run A; } otherwise { run B;",
        "route A is B { run A; } otherwise { route A is A { set missing = A; } }",
        "batch b = [A]; slot i = I64.-1; batchget b @i into v",
        "batch b = [A]; batchset b 1 = B",
        "intrinsics on; run Compute(eq,I64.1,Int(1))",
        "assert A is Pair($a,$b,$c,$d)",
        "until A is B within 0 { }",
        "batch b = []; batchrepeat b = -0 A",
        "data v = float 1e-9999",
        "slot x = Text.0; slottodata x into y",
        "floatfield a 1 1 1; floatset a 1 0 3",
        "intrinsics on; search s = A until A; intrinsics off; searchpump s 1",
    ):
        source.write_text(text)
        result=run("--run",source,False)
        assert result.stderr
        print("PASS: rejected invalid source",repr(text),flush=True)
