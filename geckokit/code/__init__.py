"""Builds a mod's C code with devkitPPC into a new text section at the start of the arena and applies its hooks, each
checked against the retail DOL. arena_instructions maps each lis/addi pair in OSInit that sets the arena to its retail
value.
"""
import os
import re
import struct
import subprocess
import tempfile
import zlib
from collections import namedtuple
from contextlib import chdir, contextmanager, nullcontext
from pathlib import Path

from geckokit.disc import DOL_SECTIONS

# geckokit.h and the headers a game's code can include, such as inflate.h
HEADERS = sorted(Path(__file__).parent.glob("*.h"))

# No .bss: variables go in .data (STATE in geckokit.h). .eh_frame is discarded, or it keeps its room between .rodata
# and .data even when objcopy drops its bytes.
SECTION_LAYOUT = """SECTIONS
{{
    /DISCARD/ : {{ *(.eh_frame) *(.comment) *(.gnu.attributes) }}
    . = {:#x};
    .text : {{ *(.text) }}
    .rodata : {{ *(.rodata*) }}
    .data : {{ *(.data) }}
    . += 8;
    .sdata : {{ *(.sdata) }}
}}
"""

# to: our function, the new word for WORD, None for CODE
Hook = namedtuple("Hook", "kind address instruction original to part")

# Payload header: magic, version, CRC-32 of the retail bytes it replaces, change count, our code's address and size,
# handoff address
PAYLOAD = struct.Struct(">4sIIIIII")
PAYLOAD_MAGIC = b"GKPL"
PAYLOAD_VERSION = 2
CHANGE = struct.Struct(">II")           # address and size, then the bytes in words


class Dol:
    """A main.dol, read and written by game address."""
    def __init__(self, data):
        self.data = bytearray(data)

    def _offset(self, address, size):
        fields = DOL_SECTIONS.unpack_from(self.data)
        for section in range(18):
            start, length = fields[18 + section], fields[36 + section]
            if fields[section] and start <= address and address + size <= start + length:
                return fields[section] + address - start
        raise ValueError(f"{address:#x} isn't in a section")

    def read(self, address, size):
        offset = self._offset(address, size)
        return bytes(self.data[offset:offset + size])

    def write(self, address, data):
        offset = self._offset(address, len(data))
        self.data[offset:offset + len(data)] = data

    def sections(self):
        """(file offset, address, size) of each section."""
        fields = DOL_SECTIONS.unpack_from(self.data)
        return [(fields[i], fields[18 + i], fields[36 + i]) for i in range(18) if fields[i]]

    def add_text(self, address, data):
        """A new text section at the end of the file."""
        fields = list(DOL_SECTIONS.unpack_from(self.data))
        section = fields[:7].index(0)
        end = max(fields[i] + fields[36 + i] for i in range(18) if fields[i])
        fields[section], fields[18 + section], fields[36 + section] = end, address, len(data)
        DOL_SECTIONS.pack_into(self.data, 0, *fields)
        self.data[end:end + len(data)] = data


def c_list(items):
    """A C initializer of strings already in C."""
    return "{" + ", ".join(items) + "}"


def word(dol, address):
    return int.from_bytes(dol.read(address, 4), "big")


def write_words(dol, words):
    for address, value in words.items():
        dol.write(address, value.to_bytes(4, "big"))


def call_target(dol, address):
    """Where the bl at address jumps to."""
    instruction = word(dol, address)
    assert instruction & 0xFC000003 == 0x48000001, f"no bl at {address:#x}"
    return address + (instruction & 0x3FFFFFC) - (instruction & 0x2000000) * 2


def string(dol, address):
    text = dol.read(address, 64)
    return text[:text.index(0)].decode("ascii")


def symbols(source):
    """The names in source/game.ld, written as Name = 0x8XXXXXXX;"""
    text = re.sub(r"/\*.*?\*/", "", (source / "game.ld").read_text(), flags=re.S)
    found = re.findall(r"^(\w+) = (0x[0-9A-F]{8});", text, re.M)
    assert len({name for name, _ in found}) == len(found), "a name twice in game.ld"
    return {name: int(address, 16) for name, address in found}


def parts(source, kind):
    """Sorted by file name, so the thunks in hooks.h keep their order when a part moves to another folder."""
    return sorted(source.rglob(f"*.{kind}"), key=lambda part: (part.name, str(part)))


def hooks(source):
    """The hooks in the .c files, each on its own line; only a CODE_HOOK, a table entry, is indented."""
    found = []
    for header in parts(source, "h"):
        assert "_HOOK(" not in header.read_text(), \
            f"{header.relative_to(source)}: a hook in a header, where none is read"
    for path in parts(source, "c"):
        part = path.relative_to(source)
        text = re.sub(r"/\*.*?\*/", "", path.read_text(), flags=re.S)
        declared = re.findall(r"^( *)(\w+)_HOOK\((.*?)\)", text, re.M)
        assert len(declared) == text.count("_HOOK("), f"{part}: a hook that isn't on its own line"
        for indent, kind, args in declared:
            assert bool(indent) == (kind == "CODE"), \
                f"{part}: {kind}_HOOK({args}): only a CODE_HOOK, a table entry, is indented"
            address, *middle, to = args.split(", ")
            instruction = original = None
            if kind == "ENTRY":
                instruction, original = middle
            elif kind in ("CALL", "VTABLE"):
                (original,) = middle
            elif kind in ("BRANCH", "LINK"):
                (instruction,) = middle
            elif kind == "WORD":
                (instruction,) = middle
                to = int(to, 16)
            elif kind == "CODE":
                assert not middle, f"{part}: CODE_HOOK({args}) has more than the address and the instruction"
                instruction, to = to, None
            else:
                raise AssertionError(f"unexpected hook in {part}: {kind}_HOOK({args})")
            found.append(Hook(kind, int(address, 16), instruction and int(instruction, 16), original, to, str(part)))
    assert len({hook.address for hook in found}) == len(found), "two hooks at one address"
    for kind, field in (("BRANCH", "to"), ("ENTRY", "original")):
        names = [getattr(hook, field) for hook in found if hook.kind == kind]
        assert len(set(names)) == len(names), f"two {kind}_HOOKs for one {field}, which has one {field}_return or _rest"
    return found


def check(dol, hooks, symbols):
    """Checks each hook against the word at its address, so a hook at a word the game's dol_patch.py already changed
    also fails."""
    for hook in hooks:
        where = f"{hook.part}: {hook.address:#x}"
        if hook.kind == "CALL":
            assert call_target(dol, hook.address) == symbols[hook.original], f"unexpected bl at {where}"
        elif hook.kind == "VTABLE":
            assert word(dol, hook.address) == symbols[hook.original], f"unexpected slot at {where}"
        else:
            assert word(dol, hook.address) == hook.instruction, f"unexpected instruction at {where}"
            assert hook.kind != "ENTRY" or symbols[hook.original] == hook.address, \
                f"{hook.original} doesn't start at {where}"


def entry_thunks(hooks):
    """hooks.h: the original of every ENTRY_HOOK as a thunk, its first instruction and a branch to the rest."""
    thunks = []
    for hook in hooks:
        if hook.kind == "ENTRY":
            assert hook.instruction >> 26 not in (16, 18), f"the first instruction of {hook.original} is a branch"
            thunks.append(f"    .globl {hook.original}\n{hook.original}:\n"
                          f"    .long 0x{hook.instruction:08X}              "
                          f"# the first instruction of 0x{hook.address:08X}\n"
                          f"    b {hook.original}_rest\n")
    return 'asm(R"(\n    .pushsection .text\n' + "".join(thunks) + '    .popsection\n)");\n'


def linker_symbols(symbols, hooks):
    """symbols.txt for the linker, with <to>_return for every BRANCH_HOOK and <original>_rest for every ENTRY_HOOK."""
    thunked = {hook.original for hook in hooks if hook.kind == "ENTRY"}
    names = {name: address for name, address in symbols.items() if name not in thunked}
    names.update({f"{hook.to}_return": hook.address + 4 for hook in hooks if hook.kind == "BRANCH"})
    names.update({f"{hook.original}_rest": hook.address + 4 for hook in hooks if hook.kind == "ENTRY"})
    return "".join(f"{name} = {address:#x};\n" for name, address in names.items())


@contextmanager
def workspace(data, source):
    """A work folder with the parts and geckokit's headers; GECKOKIT_KEEP names a folder to keep it in, for
    geckokit.code.same."""
    keep = os.environ.get("GECKOKIT_KEEP")
    with nullcontext(keep) if keep else tempfile.TemporaryDirectory(prefix="dol_patch_") as tmp, chdir(tmp):
        for part in [*parts(source, "c"), *parts(source, "h")]:
            copy = part.relative_to(source)
            copy.parent.mkdir(parents=True, exist_ok=True)
            copy.write_text(part.read_text())
        for header in HEADERS:
            Path(header.name).write_text(header.read_text())
        yield Dol(data)


def tool(name):
    """A devkitPPC program. GECKOKIT_TOOLS is set by env.sh."""
    devkit = Path(os.environ["GECKOKIT_TOOLS"]) / "devkitPPC"
    return str(devkit / "bin" / f"powerpc-eabi-{name}{'.exe' if os.name == 'nt' else ''}")


def run(*arguments):
    subprocess.run(arguments, check=True)


def branch(address, target, link):
    """The b or bl at address to target."""
    offset = target - address
    assert offset % 4 == 0 and -0x2000000 <= offset < 0x2000000, f"no branch from {address:#x} to {target:#x}"
    return 0x48000000 | offset & 0x3FFFFFC | link


def names_in_map(section):
    """{name: address} of a section in project.map."""
    lines = Path("project.map").read_text().splitlines()
    first = next(number for number, line in enumerate(lines) if line.startswith(section)) + 3
    names = {}
    for line in lines[first:]:
        if not line.strip():
            break
        address, name, *_ = line.split()
        names[name] = int(address, 16)
    return names


def build(dol, main, symbols, hooks, arena, arena_instructions):
    """Builds main at arena, applies the hooks and moves the arena past our section. Returns the DOL and our
    variables' addresses. The parts are compiled as one file, so two statics with the same name would clash;
    -Wredundant-decls catches that."""
    for address, value in arena_instructions.items():
        assert word(dol, address) == 0x3C600000 | (value + 0x8000) >> 16 & 0xFFFF and \
            word(dol, address + 4) == 0x38630000 | value & 0xFFFF, f"no lis/addi of {value:#x} at {address:#x}"
    check(dol, hooks, symbols)
    start = (arena + 31) & ~31
    Path("hooks.h").write_text(entry_thunks(hooks))
    Path("symbols.txt").write_text(linker_symbols(symbols, hooks))
    Path("section.ld").write_text(SECTION_LAYOUT.format(start))
    # The games keep paired singles in f14 to f31 across calls, and a stfd saves only half of one
    flags = tuple(f"-ffixed-fr{register}" for register in range(14, 32))
    flags += ("-DGECKOKIT_DEBUG",) if os.environ.get("GECKOKIT_DEBUG") else ()
    # So a part in a subfolder finds the generated headers at the top level
    flags += ("-iquote", ".")
    # The assembly is kept for code.same
    run(tool("gcc"), main, "-S", "-o", f"{main}.s", "-O1", "-W", "-Wall", "-Wextra", "-Wredundant-decls", "-Werror",
        *flags, "-MMD", "-MF", "parts.d")
    run(tool("gcc"), "-c", f"{main}.s", "-o", f"{main}.o")
    # A part main doesn't include would silently leave out its hooks
    included = {Path(name).as_posix() for name in re.findall(r"\S+\.c\b", Path("parts.d").read_text())}
    missing = [part.as_posix() for part in Path(".").rglob("*.c") if part.as_posix() not in included]
    assert not missing, f"not included by {main}: {missing}"
    run(tool("ld"), "-Os", "-T", "section.ld", "-T", "symbols.txt", "-o", "project.o", f"{main}.o",
        "-Map", "project.map")
    run(tool("objcopy"), "project.o", "project.bin", "-O", "binary", "-g", "-S")
    sections = re.findall(r"^\.s?bss\S*\s+0x\w+\s+0x(\w+)", Path("project.map").read_text(), re.M)
    assert not any(int(size, 16) for size in sections), "variables in .bss fall outside the section (STATE)"
    code = Path("project.bin").read_bytes()
    dol.add_text(start, code)
    functions = names_in_map(".text")
    end = (start + len(code) + 31) & ~31
    words = {}
    for hook in hooks:
        if hook.kind == "WORD":
            words[hook.address] = hook.to
        elif hook.kind in ("ENTRY", "BRANCH", "CALL", "LINK"):
            words[hook.address] = branch(hook.address, functions[hook.to], hook.kind in ("CALL", "LINK"))
        elif hook.kind == "VTABLE":
            words[hook.address] = functions[hook.to]
    for address in arena_instructions:
        # lis r3 and addi r3,r3 as the game has them, since Swiss searches for OSInit by these
        words |= {address: 0x3C600000 | (end + 0x8000) >> 16 & 0xFFFF, address + 4: 0x38630000 | end & 0xFFFF}
    write_words(dol, words)
    return bytes(dol.data), names_in_map(".data")


def payload(retail, dol, handoff=0):
    """Turns dol, made by build, into a payload: our code (the section build added) plus the bytes it changes in
    retail, for a loader that patches the retail DOL in memory. handoff: the address of a variable in our code where
    the loader leaves what it found (boot.dol: an IsoRuns from iso.h), or 0."""
    retail, dol = Dol(retail), Dol(dol)
    old = retail.sections()
    changes, replaced = bytearray(), bytearray()
    count = 0
    for offset, address, size in old:
        before, after = retail.data[offset:offset + size], dol.read(address, size)
        at = 0
        while at < size:
            if before[at:at + 4] == after[at:at + 4]:
                at += 4
                continue
            end = at + 4
            while end < size and before[end:end + 4] != after[end:end + 4]:
                end += 4
            changes += CHANGE.pack(address + at, end - at) + after[at:end]
            replaced += before[at:end]
            count += 1
            at = end
    (_, start, length), = [section for section in dol.sections() if section[1:] not in [s[1:] for s in old]]
    head = PAYLOAD.pack(PAYLOAD_MAGIC, PAYLOAD_VERSION, zlib.crc32(replaced), count, start, length, handoff)
    return head + bytes(changes) + dol.read(start, length)


def apply(retail, data):
    """Applies a payload to retail, as the loader does in memory."""
    magic, version, crc, count, start, length, _ = PAYLOAD.unpack_from(data)
    assert magic == PAYLOAD_MAGIC and version == PAYLOAD_VERSION, "not a payload of this version"
    dol, at, replaced = Dol(retail), PAYLOAD.size, bytearray()
    for _ in range(count):
        address, size = CHANGE.unpack_from(data, at)
        at += CHANGE.size
        replaced += dol.read(address, size)
        dol.write(address, data[at:at + size])
        at += size
    assert zlib.crc32(replaced) == crc, "a different retail DOL"
    dol.add_text(start, data[at:at + length])
    return bytes(dol.data)
