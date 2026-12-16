#!/usr/bin/env python3
"""Runs import-miner on the fixtures and compares every result file with tests/expected.

usage: run.py <import-miner binary> [--update]     (--update rewrites the expected files: review the diff)
"""
import os, pathlib, subprocess, sys, tempfile

HERE = pathlib.Path(__file__).resolve().parent
EXPECTED = HERE / "expected"
binary = pathlib.Path(sys.argv[1]).resolve()
failures = 0


def run(*args):
    return subprocess.run([str(binary), *map(str, args)], capture_output=True, text=True, encoding="utf-8")


def check(name, actual, expected):
    global failures
    if actual == expected:
        print("ok  ", name)
        return
    failures += 1
    print("FAIL", name)
    a, e = str(actual).splitlines(), str(expected).splitlines()
    for line in e: line in a or print("   missing   ", line)
    for line in a: line in e or print("   unexpected", line)
    if sorted(a) == sorted(e): print("   same lines, different order or line ends")


def results(folder):
    return {f.name: f.read_bytes().decode("utf-8") for f in sorted(folder.iterdir())}


with tempfile.TemporaryDirectory() as tmp:
    tmp = pathlib.Path(tmp)

    # one CSV per fixture folder, plus the report
    out = tmp / "new" / "out"
    done = run(HERE / "fixtures", out)
    actual = results(out)
    if "--update" in sys.argv:
        EXPECTED.mkdir(exist_ok=True)
        for old in EXPECTED.iterdir(): old.unlink()
        for name, text in actual.items(): (EXPECTED / name).write_bytes(text.encode("utf-8"))
    expected = results(EXPECTED)
    check("exit code", done.returncode, 0)
    check("result files", "\n".join(actual), "\n".join(expected))
    for name in expected: check(name, actual.get(name, ""), expected[name])

    # same bytes with one thread; results of an earlier run are removed, other files are not
    (out / "gone-imports.csv").write_text("old")
    (out / "other.txt").write_text("keep")
    run(HERE / "fixtures", out, 1)
    check("one thread, second run", results(out), {**actual, "other.txt": "keep"})

    # a target that is one repository, although it has subfolders; a name with a space and a non-ASCII letter
    repo = tmp / "my răpo"
    (repo / ".git").mkdir(parents=True)
    (repo / "src").mkdir()
    (repo / "src" / "a.py").write_text("import os\n")
    run(repo, tmp / "one")
    check("single repository", results(tmp / "one")["my răpo-imports.csv"],
          "file,language,import,kind,names,line\nsrc/a.py,python,os,normal,,1\n")

    # a folder without subfolders is one project too
    flat = tmp / "flat"
    flat.mkdir()
    (flat / "a.py").write_text("import os\n")
    run(flat, tmp / "flat-out")
    check("flat folder", sorted(results(tmp / "flat-out")), ["flat-imports.csv", "import-miner-report.csv"])

    # files next to the projects, and files that cannot be read, are reported
    many = tmp / "many"
    (many / "p").mkdir(parents=True)
    (many / "loose.py").write_text("import os\n")
    (many / "p" / "locked.py").write_text("import os\n")
    (many / "p" / "open.py").write_text("import sys\n")
    expected = ",loose.py,outside_projects,\n"
    if os.name == "posix" and os.geteuid() != 0:
        (many / "p" / "locked.py").chmod(0)
        expected = "p,locked.py,unreadable,Permission denied\n" + expected
    done = run(many, tmp / "many-out")
    check("report", results(tmp / "many-out")["import-miner-report.csv"], "project,path,problem,detail\n" + expected)
    check("goes on after a bad file", "open.py,python,sys" in results(tmp / "many-out")["p-imports.csv"], True)

    # paths longer than the 260 characters Windows allows by default
    deep = tmp / "deep" / "p"
    long_dir = "/".join(["d" * 60] * 5)
    prefix = "\\\\?\\" if os.name == "nt" else ""
    os.makedirs(prefix + str(deep / long_dir))
    with open(prefix + str(deep / long_dir / "a.py"), "w") as f: f.write("import os\n")
    run(tmp / "deep", tmp / "deep-out")
    check("long path", results(tmp / "deep-out")["p-imports.csv"].splitlines()[1:], [f"{long_dir}/a.py,python,os,normal,,1"])
    if os.name == "nt": subprocess.run(["cmd", "/c", "rmdir", "/s", "/q", prefix + str(tmp / "deep")])

    check("missing target", run(tmp / "nope", tmp / "x").returncode, 1)
    check("no arguments", run().returncode, 2)

print("all good" if not failures else f"{failures} failed")
sys.exit(1 if failures else 0)
