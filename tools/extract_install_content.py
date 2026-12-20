#!/usr/bin/env python3
"""Copy Halo 4's two content packages (War Games and Spartan Ops) out of the second disc's image.

The app uses each package in place when the file is in its Documents folder under its own name.
"""

import argparse
import hashlib
from pathlib import Path
import sys

TOOLS = Path(__file__).resolve().parent
sys.path.insert(0, str(TOOLS))
from verify_disc import DiscImage

PACKAGES = {
    "6EA75209998E503CD58BDF9618ED283156A2D8EE4D": (2048077824, "aaaabb4d4bae2a804636c903601a28b41408534dda8c85289cb495d65c33d336"),
    "E25A9996DBF25D25C7C6235FFD30BAF4E5D543044D": (1548521472, "18637028b142c1443497da3422bbbffa6b0ff85296fb81a148989fda40df8985"),
}


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("install_disc", type=Path, help="the second disc's ISO")
    parser.add_argument("destination", type=Path, help="folder to write the packages into")
    args = parser.parse_args()
    try:
        with args.install_disc.open("rb") as stream:
            image = DiscImage(stream, args.install_disc.stat().st_size)
            args.destination.mkdir(parents=True, exist_ok=True)
            for name, (size, sha256) in PACKAGES.items():
                # find_file reports a missing file, as on the game disc, which has no packages.
                entry = image.find_file(f"content/0000000000000000/4d530919/00000002/{name}")
                if entry.length != size:
                    raise ValueError(f"unexpected size {entry.length} for {name}")
                target = args.destination / name
                digest = hashlib.sha256()
                stream.seek(entry.offset)
                left = entry.length
                with target.open("wb") as out:
                    while left:
                        block = stream.read(min(left, 64 << 20))
                        if not block:
                            raise ValueError("the image ended inside a package")
                        digest.update(block)
                        out.write(block)
                        left -= len(block)
                if digest.hexdigest() != sha256:
                    target.unlink()
                    raise ValueError(f"{name} differs from the one this port was tested with")
                print(f"Wrote {target} ({size} bytes)")
    except (OSError, ValueError) as exc:
        parser.exit(1, f"FAIL: {exc}\n")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
