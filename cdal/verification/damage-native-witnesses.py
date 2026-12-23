"""Verify PSM's stock HP profiles against exact published CDAL databases."""
import argparse
import bisect
import re
import struct
from pathlib import Path

import pefile
from cdal_tools import binfmt


def verify(executable, database):
    source = Path(__file__).resolve().parents[1] / "source" / "src" / "pack_damage.cpp"
    source = source.read_text(encoding="utf-8")
    db = binfmt.read(database.read_bytes())
    entries = {entry.id: entry for entry in db.entries}

    def public_site(id):
        entry = entries[id]
        assert entry.status in ("resolved", "verified") and entry.kind in ("function", "code"), entry
        return entry.value

    image = pefile.PE(executable, fast_load=True)
    assert (db.pe_timestamp, db.size_of_image) == (
        image.FILE_HEADER.TimeDateStamp, image.OPTIONAL_HEADER.SizeOfImage
    ), "CDAL database does not match the stock PE"
    directory = image.OPTIONAL_HEADER.DATA_DIRECTORY[3]
    rows = list(struct.iter_unpack("<III", image.get_data(directory.VirtualAddress, directory.Size)))
    starts = [row[0] for row in rows]

    def owner(address):
        begin, end, unwind = rows[bisect.bisect_right(starts, address) - 1]
        assert begin <= address < end and image.get_section_by_rva(address).Characteristics & 0x20000000
        for _ in range(8):
            flags, _, count, _ = image.get_data(unwind, 4)
            if not (flags >> 3) & 4:
                return begin
            chained = unwind + 4 + ((count + 1) & ~1) * 2
            begin, end, unwind = struct.unpack("<III", image.get_data(chained, 12))
        raise AssertionError(f"unexpected chained owner at {address:#x}")

    def native_bytes(name, address):
        match = re.search(rf"{name}\{{([^}}]+)}}", source)
        assert match is not None, name
        expected = bytearray(int(value, 16) for value in re.findall(r"0x[0-9a-f]+", match[1]))
        assert image.get_data(address, len(expected)) == expected, f"{name} @ {address:#x}"

    def branch(address, opcode=0xE8):
        code = image.get_data(address, 5)
        assert code[0] == opcode, hex(address)
        return address + 5 + struct.unpack_from("<i", code, 1)[0]

    dispatcher, worker, lookup, apply, reader, setter = map(public_site, (10, 385, 47, 223, 157, 1001))
    dispatcher_call, setter_return, prepared, returned, mapped = map(public_site, (6406, 6407, 6375, 6410, 6342))
    placement = prepared - worker
    assert placement in (0x2C1, 0x2C7), f"unsupported HP worker placement {placement:#x}"
    expanded = placement == 0x2C7

    native_bytes("kDispatcherEntry", dispatcher)
    native_bytes("arguments", dispatcher_call - 9)
    native_bytes("kHpPrologue", worker)
    native_bytes("kExpandedHpSelection" if expanded else "kCompactHpSelection", worker + 0x76)
    native_bytes("kForcedTerminalTest", worker + (0x175 if expanded else 0x16F))
    native_bytes("kCandidateSelection", prepared - 0x2B)
    native_bytes("kPreparedApply", prepared)
    native_bytes("kApplyDeltaEntry", apply)
    native_bytes("kApplyDeltaBounds", apply + 0x4C)
    native_bytes("kApplyDeltaUpperBounds", apply + 0x68)
    native_bytes("kApplyDeltaCompareCandidate", apply + 0x5E)
    unchanged = public_site(6408)
    for offset in (0x58, 0x78):
        site = apply + offset
        opcode, displacement = struct.unpack("<2si", image.get_data(site, 6))
        assert opcode == b"\x0f\x84" and site + 6 + displacement == unchanged, hex(site)
    assert owner(unchanged) == apply
    native_bytes("kMappedDeltaCall", mapped + 0x25)

    assert owner(dispatcher_call) == owner(dispatcher_call + 5) == dispatcher
    assert branch(dispatcher_call) == worker
    assert owner(prepared) == owner(returned) == worker and returned - prepared == 35
    assert branch(prepared - 5) == lookup
    assert branch(branch(returned - 5), 0xE9) == mapped
    assert owner(mapped + 0x31) == mapped
    assert branch(mapped + 0x20) == lookup and branch(mapped + 0x31) == apply
    assert owner(setter_return - 5) == owner(setter_return) == apply
    assert branch(apply + 0x36) == reader and branch(setter_return - 5) == setter
    print(f"{db.build}: HP stock profile passed with dispatcher {dispatcher:#x}, worker {worker:#x}, "
          f"prepared {prepared:#x}, return {returned:#x}, and mapped delta {mapped:#x}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("database", type=Path)
    args = parser.parse_args()
    verify(args.executable, args.database)
