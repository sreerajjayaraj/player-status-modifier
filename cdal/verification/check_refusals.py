"""Run the PSM startup test against isolated, deliberately mismatched CDAL inputs."""
from pathlib import Path
import argparse
import subprocess
import tempfile

from cdal_tools import binfmt


def run(probe, image, folder, filename, data, expected):
    folder.mkdir()
    (folder / filename).write_bytes(data)
    p = subprocess.run([probe, image, folder, "--combat-present"], cwd=folder,
                       capture_output=True, text=True, timeout=45)
    lines = p.stdout.splitlines()
    refused = {line[4:] for line in lines if line.startswith("OFF ")}
    if (p.returncode != (1 if expected else 0) or refused != expected or
            not {"READY Actor", "READY Damage", "READY Spirit"}.issubset(lines)):
        raise RuntimeError(f"{folder.name} expected {expected} got {refused} exit {p.returncode}\n{p.stdout}\n{p.stderr}")
    print(f"PASS {folder.name} {sorted(refused)}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("probe", type=Path)
    parser.add_argument("image", type=Path)
    parser.add_argument("catalog", type=Path)
    args = parser.parse_args()
    probe, image = args.probe.resolve(), args.image.resolve()
    data = args.catalog.read_bytes()
    filename = args.catalog.name
    cases = [
        ("CharacterInfo::StatusGroupInfo", {"Oxygen"}),
        ("ClientFrameEventCallMercenaryReservedSlot::Slot1_AfterSpawn",
         {"Mount controls", "Reserve observer", "Village branch", "Roof branch"}),
        ("DragonSummon::VillageRestrict_Branch", {"Village branch"}),
        ("DragonSummon::RoofRestrict_Test", {"Roof branch"}),
        ("TrocTrRideOffByServerAck::Receive_RideOffCall", {"Town diagnostic"}),
        ("InventoryTransfer::PrepareInsertRecords", {"Item gain"}),
        ("Inventory::GetHolder", {"Item gain"}),
    ]
    with tempfile.TemporaryDirectory(prefix="psm-catalogs-") as temp:
        root = Path(temp)
        run(probe, image, root / "stock", filename, data, set())
        for name, expected in cases:
            catalog = binfmt.read(data)
            entry, = [e for e in catalog.entries if e.name == name]
            entry.value += 1
            run(probe, image, root / name.replace("::", "-"), filename,
                binfmt.write(catalog), expected)


if __name__ == "__main__":
    main()
