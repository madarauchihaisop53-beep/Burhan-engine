#!/usr/bin/env python3
"""Verify the JNI surface of a built libburhan_engine.so.

Used by scripts/verify-arm64-abi.sh. Confirms that the library is an AArch64 shared object and
that the exported `Java_..._BurhanNative_native*` symbols are exactly the ones declared in
jni_bridge.cpp (which mirror the Kotlin `external fun` declarations).

Works with pyelftools when installed and falls back to a small built-in ELF parser.
"""

import re
import struct
import sys

PREFIX = "Java_com_burhan_engine_nativebridge_BurhanNative_"
EXPECTED_SOURCE = "app/src/main/cpp/editor_bridge/jni_bridge.cpp"


def _cstr(blob: bytes, offset: int) -> str:
    end = blob.find(b"\x00", offset)
    return blob[offset:end].decode("utf-8", "replace")


def read_dynsym(path: str):
    try:
        from elftools.elf.elffile import ELFFile  # type: ignore
    except ImportError:
        ELFFile = None

    if ELFFile is not None:
        with open(path, "rb") as handle:
            elf = ELFFile(handle)
            return (
                elf["e_machine"],
                elf["e_type"],
                {s.name for s in elf.get_section_by_name(".dynsym").iter_symbols() if s.name},
            )

    data = open(path, "rb").read()
    if data[:4] != b"\x7fELF" or data[4] != 2:
        raise SystemExit("not a 64-bit ELF file")
    machine = {0xB7: "EM_AARCH64", 0x3E: "EM_X86_64"}.get(
        struct.unpack_from("<H", data, 18)[0], "unknown"
    )
    kind = {3: "ET_DYN", 2: "ET_EXEC"}.get(struct.unpack_from("<H", data, 16)[0], "unknown")

    shoff = struct.unpack_from("<Q", data, 0x28)[0]
    shentsize = struct.unpack_from("<H", data, 0x3A)[0]
    shnum = struct.unpack_from("<H", data, 0x3C)[0]
    shstrndx = struct.unpack_from("<H", data, 0x3E)[0]

    sections = []
    for index in range(shnum):
        base = shoff + index * shentsize
        fields = struct.unpack_from("<IIQQQQIIQQ", data, base)
        sections.append(
            {
                "name_off": fields[0],
                "offset": fields[4],
                "size": fields[5],
                "link": fields[6],
                "entsize": fields[9],
                "type": fields[1],
            }
        )

    shstr = sections[shstrndx]
    shstr_data = data[shstr["offset"]: shstr["offset"] + shstr["size"]]

    names = set()
    for section in sections:
        if _cstr(shstr_data, section["name_off"]) != ".dynsym":
            continue
        strtab = sections[section["link"]]
        strtab_data = data[strtab["offset"]: strtab["offset"] + strtab["size"]]
        for offset in range(0, section["size"], section["entsize"] or 24):
            name_off = struct.unpack_from("<I", data, section["offset"] + offset)[0]
            if name_off:
                names.add(_cstr(strtab_data, name_off))
    return machine, kind, names


def main() -> int:
    library = sys.argv[1]
    bridge = sys.argv[2] if len(sys.argv) > 2 else EXPECTED_SOURCE
    machine, kind, symbols = read_dynsym(library)
    if machine != "EM_AARCH64":
        raise SystemExit(f"wrong machine: {machine}")
    if kind != "ET_DYN":
        raise SystemExit(f"not a shared object: {kind}")

    exported = {name for name in symbols if name.startswith(PREFIX)}
    expected = {
        PREFIX + name for name in re.findall(r"BurhanNative_(native\w+)\(", open(bridge).read())
    }

    print(f"   ELF AArch64 shared object, {len(exported)} JNI exports")
    missing = expected - exported
    extra = exported - expected
    if missing or extra:
        for name in sorted(missing):
            print("   MISSING:", name)
        for name in sorted(extra):
            print("   UNEXPECTED:", name)
        return 1
    for name in sorted(exported):
        print("   ok", name)
    return 0


if __name__ == "__main__":
    sys.exit(main())
