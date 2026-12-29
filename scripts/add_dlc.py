#!/usr/bin/env python3
"""Install the user's own Tokyo Jungle DLC into the game folder.

    add_dlc.py --game <prepared game folder> <folder or .pkg/.rap files>...

The game has 21 DLC slots. Each is one licence file, USRDIR/data/dlc/dlcXXXX.edat,
that unlocks an animal or costume. A .rap belongs to a .pkg by its name (the
content ID, or the same name as the package). Nothing is unlocked without its
package and licence. European (NPEA00275) and North American (NPUA80523)
packages hold the same slot files; sumeriangod/TokyoJungleRecomp reports a North
American one working in the European game. Keys are never printed or stored.
"""
import argparse
import os
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile

import prepare_native_inputs as native
from rap_license import rap_to_klicensee

RELEASES = (native.EXPECTED_ID, "NPUA80523")
SLOTS = {"USRDIR/data/dlc/dlc%04X.edat" % n for n in (*range(0x0000, 0x000C), *range(0x1000, 0x1009))}


def collect(paths):
    pkgs, raps = [], {}
    for path in paths:
        files = sorted(path.rglob("*")) if path.is_dir() else [path]
        if not path.exists():
            raise ValueError("not found: %s" % path)
        for file in files:
            if file.suffix.lower() == ".pkg":
                pkgs.append(file)
            elif file.suffix.lower() == ".rap":
                raps[file.stem.upper()] = file
    return pkgs, raps


def licence_key(raps, content_id, pkg, key_vault_h):
    rap = raps.get(content_id.upper()) or raps.get(pkg.stem.upper())
    if rap is None:
        raise ValueError("needs its licence, %s.rap" % content_id)
    data = rap.read_bytes()
    if len(data) != 16:
        raise ValueError("%s must be exactly 16 bytes" % rap.name)
    return rap_to_klicensee(data, key_vault_h)


def install(pkg, raps, assets, key_vault_h=None):
    """Install one package; return the slots it filled."""
    package = native.Package(pkg)
    if not any(release in package.content_id for release in RELEASES):
        raise ValueError("is for %s, not Tokyo Jungle (%s)" % (package.content_id, " or ".join(RELEASES)))
    names = [n for n in package.entries if n in SLOTS]
    if not names:
        raise ValueError("holds no Tokyo Jungle DLC licence file")
    ready = []
    with tempfile.TemporaryDirectory(prefix=".dlc-", dir=assets) as temp:
        temp = Path(temp)
        for name in names:
            edat = package.blob(name)
            if len(edat) < 0x100 or edat[:4] != b"NPD\0":
                raise ValueError("has a licence file that is not an EDAT")
            content_id = edat[0x10:0x40].split(b"\0", 1)[0].decode("ascii", "replace")
            out = temp / Path(name).name
            if struct.unpack_from(">I", edat, 8)[0] & 3 == 3:
                out.write_bytes(edat)          # free licence: the game opens it with its own key
            else:
                key = licence_key(raps, content_id, pkg, key_vault_h)
                encrypted = temp / "encrypted"
                encrypted.write_bytes(edat)
                env = dict(os.environ, PS3_RIF_KEY=key.hex())
                result = subprocess.run([str(native.edat_tool(temp)), str(encrypted), str(out)], env=env,
                                        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
                if result.returncode or not out.exists() or \
                        out.stat().st_size != struct.unpack_from(">Q", edat, 0x88)[0]:
                    raise ValueError("does not match its .rap licence")
            ready.append((out, assets / name))
        for source, target in ready:
            target.parent.mkdir(parents=True, exist_ok=True)
            os.replace(source, target)
    return [re.search(r"dlc(\w{4})\.edat", name).group(1) for name in names]


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--game", type=Path, required=True)
    parser.add_argument("--key-vault-h", type=Path)
    parser.add_argument("files", type=Path, nargs="+")
    args = parser.parse_args(argv)
    assets = args.game / "assets"
    if not (assets / "USRDIR/data").is_dir():
        parser.error("no prepared game in %s" % args.game)
    os.umask(0o077)
    try:
        native.pinned_tools()
        pkgs, raps = collect(args.files)
    except (ValueError, OSError) as error:
        print("DLC:", error, file=sys.stderr)
        return 1
    if not pkgs:
        print("DLC: no .pkg files found", file=sys.stderr)
        return 1
    failed = 0
    for pkg in pkgs:
        try:
            print("installed %s: slot %s" % (pkg.name, ", ".join(install(pkg, raps, assets, args.key_vault_h))))
        except (ValueError, OSError, KeyError, struct.error, subprocess.CalledProcessError) as error:
            failed += 1
            print("skipped %s: %s" % (pkg.name, error if isinstance(error, ValueError) else type(error).__name__),
                  file=sys.stderr)
    have = sorted(p.name for p in (assets / "USRDIR/data/dlc").glob("dlc*.edat"))
    print("%d of %d DLC slots installed" % (len(have), len(SLOTS)))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
