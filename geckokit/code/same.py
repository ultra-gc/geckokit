"""Builds the DOL of the working tree and of a commit (HEAD by default) and lists the functions that differ, ignoring
registers and the stack frame. For checking that a cleanup changes nothing.

Run: python -m geckokit.code.same <folder> <assembly> <retail iso> [<commit>] [--diff <function> ...] -- <arguments>
     <folder> holds dol_patch.py, <assembly> is <entry>.c.s, and <arguments> go between dol_patch.py's input and
     output DOL. --diff shows the instructions of those functions.
"""
import difflib
import io
import os
import re
import subprocess
import sys
import tarfile
import tempfile
from collections import Counter
from pathlib import Path

from geckokit.disc import DOL_SECTIONS, Disc

LIBRARY = Path(__file__).resolve().parents[2]     # the folder with the package geckokit, on PYTHONPATH

# Instructions whose operands are all registers
REGISTERS = {"mr", "add", "subf", "cmpw", "cmplw", "mullw", "divw", "divwu", "or", "and", "xor", "slw", "srw", "sraw",
             "lwzx", "lhzx", "lhax", "lbzx", "stwx", "sthx", "stbx", "lfsx", "stfsx", "mtctr", "mflr", "mtlr", "extsh",
             "extsb", "addze", "neg", "fmr", "fadds", "fsubs", "fmuls", "fdivs", "fcmpu", "fneg", "fabs", "fctiwz",
             "add.", "subf.", "or.", "mr.", "extsh.", "extsb.", "cntlzw", "subfc", "subfe", "adde", "nor", "andc",
             "orc", "fmadds", "fmsubs", "fnmsubs", "frsp", "cror", "crnot", "mfcr"}
ROTATES = {"rlwinm", "rlwinm.", "slwi", "srwi", "srawi", "clrlwi", "rotlwi", "insrwi", "rlwimi"}


def build_dol(folder, library, arguments, work, dol):
    """The DOL that folder's dol_patch.py makes with that copy of geckokit, leaving the assembly in work"""
    work.mkdir()
    (work / "main.dol").write_bytes(dol)
    result = subprocess.run([sys.executable, str(folder / "dol_patch.py"), str(work / "main.dol"), *map(str, arguments),
                             str(work / "out.dol")], capture_output=True, text=True,
                            env={**os.environ, "PYTHONPATH": str(library), "GECKOKIT_KEEP": str(work)})
    if result.returncode:
        sys.exit(f"the build of {folder} failed:\n{result.stdout}{result.stderr}")
    return (work / "out.dol").read_bytes()


def differences(before, after):
    """Up to 20 words that differ, by game address"""
    header = DOL_SECTIONS.unpack_from(before)
    found = []
    for offset in range(0, min(len(before), len(after)), 4):
        if before[offset:offset + 4] != after[offset:offset + 4]:
            section = next((i for i in range(18)
                            if header[36 + i] and header[i] <= offset < header[i] + header[36 + i]), None)
            where = f"file {offset:#x}" if section is None else \
                f"{header[18 + section] + offset - header[section]:#010x}"
            found.append(f"{where}: {before[offset:offset + 4].hex()} -> {after[offset:offset + 4].hex()}")
    if len(before) != len(after):
        found.append(f"the size: {len(before)} -> {len(after)}")
    return found[:20] + ([f"... {len(found)} in all"] if len(found) > 20 else [])


def functions(assembly):
    """The instructions of every function, with its local labels as L"""
    found, name = {}, None
    for line in assembly.read_text().splitlines():
        label = re.match(r"^([A-Za-z_][\w.]*):", line)
        if label and not label[1].startswith(".L"):
            name = label[1]
            found[name] = []
        elif name and not line.lstrip().startswith(("#", ".loc", ".file")):
            found[name].append(re.sub(r"\.L\w+", "L", line.strip()))
    return found


def shape(body):
    """A function's instructions without its registers and stack frame"""
    left = Counter()
    for line in body:
        if line.startswith(".cfi") or line.startswith("addi 1,1,") or \
                re.match(r"(stw|lwz|stfd|lfd|stmw|lmw|stwu) \d+,-?\d+\(1\)$", line):
            continue
        op, _, args = line.partition(" ")
        if op in REGISTERS:
            args = re.sub(r"\b\d+\b", "r", args)
        else:
            args = re.sub(r"-?\d+\(1\)", "S(1)", args)
            args = re.sub(r"\((\d+)\)", "(r)", args)
            parts = args.split(",")
            args = ",".join("r" if re.fullmatch(r"\d+", x) and i < len(parts) - 1 else x for i, x in enumerate(parts))
            if op in ROTATES:
                args = re.sub(r"^r,\d+", "r,r", args)
        left[f"{op} {args}"] += 1
    return left


def git(folder, *args):
    return subprocess.run(["git", "-C", str(folder), *args], capture_output=True, check=True).stdout


def unpack(archive, folder):
    tarfile.open(fileobj=io.BytesIO(archive)).extractall(folder, filter="data")


def library_at(top, commit, library):
    """An archive of the submodule at the commit the game pinned, fetched when missing."""
    entry = git(top, "ls-tree", commit, library.as_posix()).decode().split()
    if not entry or entry[1] != "commit":
        sys.exit(f"{library} isn't a submodule in {commit}")
    pinned = entry[2]
    if subprocess.run(["git", "-C", str(top / library), "cat-file", "-e", pinned], capture_output=True).returncode:
        print(f"fetching {library} {pinned[:10]}, the commit {commit} was built with")
        git(top / library, "fetch", "-q", "origin", pinned)
    return git(top / library, "archive", pinned)


def main():
    args, arguments = (sys.argv[1:sys.argv.index("--")], sys.argv[sys.argv.index("--") + 1:]) if "--" in sys.argv \
        else (sys.argv[1:], [])
    if len(args) < 3:
        sys.exit("python -m geckokit.code.same <folder> <assembly> <retail iso> [<commit>] [--diff <function> ...] -- <arguments>")
    folder, assembly, iso = Path(args[0]).resolve(), args[1], Path(args[2])
    args = args[3:]
    shown = args[args.index("--diff") + 1:] if "--diff" in args else []
    commit = args[0] if args and args[0] != "--diff" else "HEAD"
    dol = Disc(iso).read("sys/main.dol")
    top = Path(subprocess.run(["git", "-C", str(folder), "rev-parse", "--show-toplevel"], capture_output=True,
                              text=True, check=True).stdout.strip())
    game, library = folder.relative_to(top), LIBRARY.relative_to(top)
    with tempfile.TemporaryDirectory(prefix="same_") as tmp:
        tmp = Path(tmp)
        unpack(git(top, "archive", commit, game.as_posix()), tmp / "base")
        unpack(library_at(top, commit, library), tmp / "base" / library)
        before = build_dol(tmp / "base" / game, tmp / "base" / library, arguments, tmp / "before", dol)
        after = build_dol(folder, LIBRARY, arguments, tmp / "after", dol)
        if before == after:
            print(f"the same DOL as {commit}")
            return 0
        a, b = functions(tmp / "before" / assembly), functions(tmp / "after" / assembly)
        differ = [name for name in a if name in b and a[name] != b[name]]
        print(f"another DOL than {commit}")
        for name in [name for name in a if name not in b]:
            print(f"  {name}: gone")
        for name in [name for name in b if name not in a]:
            print(f"  {name}: new")
        for name in differ:
            x, y = shape(a[name]), shape(b[name])
            print(f"  {name}: " + (f"before only {dict(x - y)}, after only {dict(y - x)}" if x != y else
                                   "other registers or stack frame"))
        if not differ and a.keys() == b.keys():
            print("  every function the same")
        print("  the words that differ:")
        for line in differences(before, after):
            print(f"    {line}")
        for name in shown:
            print("\n".join(difflib.unified_diff(a.get(name, []), b.get(name, []), "before", "after", lineterm="",
                                                 n=2)))
        return 1


if __name__ == "__main__":
    sys.exit(main())
