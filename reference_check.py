#!/usr/bin/env python3
"""Check reference command inventory and execute language examples on four backends."""
import pathlib
import re
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parent
manual = (ROOT / "LANGUAGE.md").read_text(encoding="utf-8")
main = (ROOT / "main.cpp").read_text().split("void run_file(", 1)[1].split("int main(", 1)[0]
ext = (ROOT / "commands09.hpp").read_text()
source = (ROOT / "source.hpp").read_text()
commands = set(re.findall(r'\b(?:command|cmd)=="([^"]+)"', main + ext))
blocks = set(re.findall(r'keyword=="([^"]+)"', source))
documented = {
    line.split()[0]
    for section in re.findall(r"```syntax\n(.*?)```", manual, re.S)
    for line in section.splitlines() if line.strip()
}
actual = commands | blocks
assert documented == actual, (actual - documented, documented - actual)
print(f"PASS: all {len(commands)} commands and {len(blocks)} block forms documented")
if len(sys.argv) == 1:
    sys.exit(0)
exe = str(pathlib.Path(sys.argv[1]).resolve())
def run(mode, path, *args, ok=True):
    result = subprocess.run([exe, mode, str(path), *args], text=True,
                            capture_output=True, timeout=60)
    assert (result.returncode == 0) == ok, (mode, result.stdout, result.stderr)
    return result

with tempfile.TemporaryDirectory() as tmp:
    root = pathlib.Path(tmp)
    def write(name, content):
        path = root / name
        path.write_text(content, encoding="utf-8")
        return path
    examples = re.findall(r"```exa\n(.*?)```", manual, re.S)
    sample = write("manual.exa", "\n".join(examples))
    literal = write("literals.exa", """intrinsics on
slot tiny = F64.0.0000000001
expect tiny == F64.1e-10
slot zero = F64.-0.0
expect zero == F64.0
slot positive = F64.+1
expect positive == F64.1
run 1e-10
run Compute(eq,Float(1.0),Float(1))
run Compute(eq,F64.1,F64.1.0)
run Compute(lt,F64.-1e-10,F64.0)
run Compute(div,Int(-7),Int(3))
slot run = Sub(R)
rule Sub($x) => R($x)
run @run
""")
    write("math.exa", "module Math\nexport Double\nrule Double($x) => Compute(add,$x,$x)\n")
    module = write("main.exa", 'import "math.exa"\nintrinsics on\nrun Math.Double(I64.21)\n')
    for backend in ("--run", "--native", "--bytecode", "--interpret"):
        out = run(backend, sample).stdout
        for expected in ("expect status passed", "expect answer passed",
                         "expect balance passed", "expect painted passed",
                         "expect combined passed", "expect tree passed",
                         "expect firstHit passed", "expect secondHit passed",
                         "hello world", "18\n28\n8.000000"):
            assert expected in out, (backend, expected, out)
        print(f"PASS: {len(examples)} reference examples ({backend})")
        out = run(backend, literal).stdout
        assert out.splitlines() == [
            "expect tiny passed", "expect zero passed", "expect positive passed",
            "1e-10", "Bool(true)", "B1.true", "B1.true", "Int(-2)", "R(R)"
        ], out
        print(f"PASS: numeric forms, boxed/packed comparisons and contextual names ({backend})")
        assert run(backend, module).stdout.strip() == "I64.42"
        print(f"PASS: module example ({backend})")
    for source_text, error in [
        ("run F64.notANumber", ""),
        ("run Float(+1)", "expected symbol"),
        ('run "hello"', "expected symbol"),
        ("intrinsics on; run Compute(mod,I64.10,I64.3)", "unknown arithmetic operation"),
        ("intrinsics on; run Compute(eq,I64.1,Int(1))", "typed operand mismatch"),
        ("rule Forever => Forever; run Forever within 10", "rewrite budget exhausted"),
        ("rule A => B; run A within 1", "rewrite budget exhausted"),
        ("intrinsics on; run Gate(I64.2,A,B)", "Gate condition"),
        ("data d = int 1; modwork data d into o", "Worker requires term or batch packet"),
    ]:
        result = run("--run", write("invalid.exa", source_text), ok=False)
        assert error in result.stderr, result.stderr
        print("PASS: rejected", repr(source_text))
    img = write("images.exa", '''rule Wrap($x) => Box($x)
saveimage "rules.exi"
sandboxrun "rules.exi" Wrap(A) into isolated
expect isolated == Box(A)
''')
    assert "expect isolated passed" in run("--run", img, "--allow-files", tmp).stdout
    print("PASS: rule image save and sandbox normalization")
