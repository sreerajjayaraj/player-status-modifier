"""Compare the public feature list with a local game image and CDAL catalog."""
import argparse
import json
from pathlib import Path

import pefile
from cdal_tools import binfmt


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path)
    parser.add_argument("catalog", type=Path)
    parser.add_argument("features", type=Path)
    args = parser.parse_args()
    catalog = binfmt.read(args.catalog.read_bytes())
    with pefile.PE(str(args.image), fast_load=True) as image:
        if (image.FILE_HEADER.TimeDateStamp, image.OPTIONAL_HEADER.SizeOfImage) != (
            catalog.pe_timestamp, catalog.size_of_image
        ):
            parser.error("Catalog fingerprint differs from this executable")
    entries = {entry.name: entry for entry in catalog.entries}
    wanted = set()
    unavailable = set()
    features = json.loads(args.features.read_text(encoding="utf-8"))["features"]
    for feature in features:
        for name in feature["ids"]:
            wanted.add(name)
            if name not in entries or entries[name].status not in ("resolved", "verified"):
                unavailable.add(name)
                print(f"Unavailable in {feature['name']} - {name}")
    if not wanted:
        parser.error("Empty feature list")
    print(f"{catalog.build} - {len(wanted - unavailable)}/{len(wanted)} distinct IDs available")
    print("Run the mapped tests separately to check native behavior.")
    return int(bool(unavailable))


if __name__ == "__main__":
    raise SystemExit(main())
