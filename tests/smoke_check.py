#!/usr/bin/env python3
"""Static smoke test for metal-gear-mc-diagonal-movement: verifies the target mg1.dll (2.0.2) layout the mod relies on
and the built package (ASI export, SHA256SUMS.txt, zip contents/hashes, installer). Read-only, no game launch.

Usage:  python smoke_check.py [game_dir] [dist_dir]
Env:    MG_DIR, MG_DIST, MOD_VERSION override the defaults; REQUIRE_ZIP=1 / REQUIRE_INSTALLER=1 make a missing
        release artifact a failure and require SHA256SUMS.txt (used by the release workflow). Build first
        (src/build.bat) to let the package checks run locally.
"""
import hashlib
import os
import re
import struct
import sys
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
_STEAM_DIR = os.path.join(os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)"),
                          r"Steam\steamapps\common\MG and MG2")
GAME_DIR = sys.argv[1] if len(sys.argv) > 1 else os.environ.get("MG_DIR", _STEAM_DIR)
DIST_DIR = sys.argv[2] if len(sys.argv) > 2 else os.environ.get(
    "MG_DIST", os.path.normpath(os.path.join(HERE, "..", "dist")))
MG1 = os.path.join(GAME_DIR, "mg1.dll")
ASI = os.path.join(DIST_DIR, "metal-gear-mc-diagonal-movement.asi")
INI = os.path.join(DIST_DIR, "metal-gear-mc-diagonal-movement.ini")
MOD_VERSION = os.environ.get("MOD_VERSION", "0.5.0")
ZIP = os.path.join(DIST_DIR, f"metal-gear-mc-diagonal-movement-{MOD_VERSION}.zip")
SETUP = os.path.join(DIST_DIR, f"metal-gear-mc-diagonal-movement-{MOD_VERSION}-setup.exe")
SHA256SUMS = os.path.join(DIST_DIR, "SHA256SUMS.txt")

EXPECTED_TIMESTAMP = 0x68EC6F56
EXPECTED_IMAGE_SIZE = 0x3D000

# name -> (signature, expected RVA in mg1.dll 2.0.2)
SIGS = {
    "walkSite": ("0F BA E1 0C 0F 83 ?? ?? ?? ?? 41 83 7C 24 3C 00 75 ?? 83 3D ?? ?? ?? ?? 00 75 ?? "
                 "8B 13 48 8B CE E8 ?? ?? ?? ?? B9 04 00 00 00 E8 ?? ?? ?? ?? B9 04 00 00 00 E9 ?? ?? ?? ??", 0x8B6B),
    "collisionSite": ("48 8D 54 24 50 48 8B CE E8 ?? ?? ?? ?? 48 8B CE E8 ?? ?? ?? ?? 83 3D ?? ?? ?? ?? 00 74", 0x8D9B),
    "setDir": ("89 51 18 44 89 41 1C C3", 0x76B0),
    "setAnim": ("40 53 48 83 EC 20 48 63 49 30 48 8D 05 ?? ?? ?? ?? 8B DA 48 8B 0C C8 "
                "E8 18 9C FF FF 48 8B C8 8B D3 48 83 C4 20 5B E9", 0x7660),
    "computeBox": ("48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 48 8B D9 48 8B FA 8B 49 10 E8 ?? ?? ?? ?? "
                   "4C 63 43 28 48 8D 35", 0x7940),
    "collide": ("40 53 55 56 57 41 54 41 56 41 57 48 83 EC 50 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 44 24 40 "
                "8B FA 48 8B D9 48 8B 0D ?? ?? ?? ?? 33 D2 4D 8B E1", 0x3440),
    "cellCollide": ("4C 89 44 24 18 55 57 41 54 41 55 41 56 41 57 48 83 EC 38 44 8B 6A 04 45 33 F6 44 8B 3A "
                    "44 8B D1 8B 4A 0C", 0x61E0),
    "telescope": ("8B 05 ?? ?? ?? ?? 83 F8 01", 0x11D74),
}

failures = 0
checks = 0


def check(cond, msg):
    global failures, checks
    checks += 1
    if not cond:
        failures += 1
        print(f"FAIL: {msg}")
    return cond


class PE:
    def __init__(self, path):
        self.d = open(path, "rb").read()
        d = self.d
        self.pe = struct.unpack_from("<I", d, 0x3C)[0]
        self.machine = struct.unpack_from("<H", d, self.pe + 4)[0]
        nsec = struct.unpack_from("<H", d, self.pe + 6)[0]
        self.timestamp = struct.unpack_from("<I", d, self.pe + 8)[0]
        optsz = struct.unpack_from("<H", d, self.pe + 20)[0]
        self.magic = struct.unpack_from("<H", d, self.pe + 24)[0]
        self.image_size = struct.unpack_from("<I", d, self.pe + 24 + 56)[0]
        self.secs = []
        off = self.pe + 24 + optsz
        for _ in range(nsec):
            name = d[off:off + 8].rstrip(b"\0").decode("latin1")
            vsize, va, rsize, rptr = struct.unpack_from("<IIII", d, off + 8)
            self.secs.append((name, va, vsize, rptr, rsize))
            off += 40
        dd = self.pe + 24 + (112 if self.magic == 0x20B else 96)
        self.exp_rva, self.exp_sz = struct.unpack_from("<II", d, dd)

    def rva2off(self, rva):
        for _, va, vsize, rptr, rsize in self.secs:
            if va <= rva < va + max(vsize, rsize):
                return rptr + (rva - va)
        return None

    def off2rva(self, off):
        for _, va, vsize, rptr, rsize in self.secs:
            if rptr <= off < rptr + rsize:
                return va + (off - rptr)
        return None

    def read(self, rva, n):
        o = self.rva2off(rva)
        return self.d[o:o + n] if o is not None else None

    def u32(self, rva):
        b = self.read(rva, 4)
        return struct.unpack("<I", b)[0] if b and len(b) == 4 else None

    def i32(self, rva):
        b = self.read(rva, 4)
        return struct.unpack("<i", b)[0] if b and len(b) == 4 else None

    def exports(self):
        names = []
        if not self.exp_rva:
            return names
        eo = self.rva2off(self.exp_rva)
        d = self.d
        nnames = struct.unpack_from("<I", d, eo + 24)[0]
        anames = struct.unpack_from("<I", d, eo + 32)[0]
        ao = self.rva2off(anames)
        for i in range(nnames):
            nr = struct.unpack_from("<I", d, ao + 4 * i)[0]
            no = self.rva2off(nr)
            names.append(d[no:d.index(b"\0", no)].decode("latin1"))
        return names


def sig_regex(sig):
    parts = []
    for tok in sig.split():
        parts.append(b"." if tok in ("?", "??") else re.escape(bytes([int(tok, 16)])))
    return re.compile(b"".join(parts), re.DOTALL)


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def check_mg1():
    if not check(os.path.exists(MG1), f"mg1.dll not found: {MG1}"):
        return
    pe = PE(MG1)
    check(pe.machine == 0x8664, f"mg1.dll machine 0x{pe.machine:x} != 0x8664")
    check(pe.timestamp == EXPECTED_TIMESTAMP, f"timestamp 0x{pe.timestamp:08X} != 0x{EXPECTED_TIMESTAMP:08X}")
    check(pe.image_size == EXPECTED_IMAGE_SIZE, f"image size 0x{pe.image_size:X} != 0x{EXPECTED_IMAGE_SIZE:X}")
    for name, (sig, expected_rva) in SIGS.items():
        hits = [m for m in sig_regex(sig).finditer(pe.d)]
        rvas = [pe.off2rva(m.start()) for m in hits]
        check(len(rvas) == 1 and rvas[0] == expected_rva,
              f"sig {name}: hits at {[hex(r) if r else None for r in rvas]} (expected single 0x{expected_rva:X})")

    # layout sanity used by the plugin
    check(SIGS["collisionSite"][1] - SIGS["walkSite"][1] == 0x230, "collisionSite - walkDecision != 0x230")
    check(pe.read(0x8D34, 4) == bytes([0x48, 0x8B, 0xCE, 0xE8]), "integrate label head bytes differ")
    check(pe.read(0x8D3C, 8) == bytes([0x48, 0x8D, 0x54, 0x24, 0x78, 0x48, 0x8B, 0xCE]), "integrate label mid bytes differ")
    check(pe.read(0x8DA8, 4) == bytes([0x48, 0x8B, 0xCE, 0xE8]), "afterCollision label bytes differ")

    # 16-direction cos/sin tables
    sin_exp = [0, 25074, 46340, 60542, 65536, 60542, 46340, 25074, 0, -25075, -46341, -60543, -65536, -60543, -46341, -25075]
    cos_exp = [65536, 60542, 46340, 25074, 0, -25075, -46341, -60543, -65536, -60543, -46341, -25075, 0, 25074, 46340, 60542]
    sin_tbl = [pe.i32(0x29F30 + 4 * i) for i in range(16)]
    cos_tbl = [pe.i32(0x29F40 + 4 * i) for i in range(16)]
    check(sin_tbl == sin_exp, f"sin table at 0x29F30 differs: {sin_tbl}")
    check(cos_tbl == cos_exp, f"cos table at 0x29F40 differs: {cos_tbl}")

    # globals referenced via rip-relative displacements from the walk site
    walk = 0x8B6B
    d88 = walk + 0x19 + pe.i32(walk + 0x15 - 1)
    d8c = walk + 0x9E + pe.i32(walk + 0x9A - 1)
    check(d88 == 0x33D88, f"d88 resolves to 0x{d88:X} (expected 0x33D88)")
    check(d8c == 0x33D8C, f"d8c resolves to 0x{d8c:X} (expected 0x33D8C)")
    tel = 0x11D74 + 6 + pe.i32(0x11D74 + 2)
    check(tel == 0x33D50, f"telescope resolves to 0x{tel:X} (expected 0x33D50)")


def check_checksums(required):
    """Validate dist/SHA256SUMS.txt (sha256sum format: "<64 hex>  <file name>")."""
    if not check(os.path.exists(SHA256SUMS), f"SHA256SUMS.txt not found: {SHA256SUMS}"):
        return {}
    entries = {}
    with open(SHA256SUMS, encoding="ascii") as f:
        lines = [ln.rstrip("\r\n") for ln in f if ln.strip()]
    check(bool(lines), "SHA256SUMS.txt is empty")
    for ln in lines:
        m = re.fullmatch(r"([0-9a-fA-F]{64})  ([^/\\]+)", ln)
        if not check(m is not None, f"SHA256SUMS.txt: malformed line: {ln!r}"):
            continue
        digest, name = m.group(1).lower(), m.group(2)
        if not check(name not in entries, f"SHA256SUMS.txt: duplicate entry {name}"):
            continue
        entries[name] = digest
    for name, digest in entries.items():
        path = os.path.join(DIST_DIR, name)
        if check(os.path.exists(path), f"SHA256SUMS.txt lists missing file: {name}"):
            check(sha256_file(path) == digest, f"SHA256SUMS.txt: hash mismatch for {name}")
    for name in required:
        check(name in entries, f"SHA256SUMS.txt is missing {name}")
    return entries


def check_package():
    require_zip = bool(os.environ.get("REQUIRE_ZIP"))
    require_installer = bool(os.environ.get("REQUIRE_INSTALLER"))
    require_release = require_zip or require_installer

    if not os.path.exists(ASI):
        if require_release:
            check(False, f"ASI not found: {ASI}")
        else:
            print(f"SKIP: {ASI} not found; package checks skipped (run src/build.bat first)")
        return
    asi = PE(ASI)
    check(asi.machine == 0x8664, f"ASI machine 0x{asi.machine:x} != 0x8664")
    check("InitializeASI" in asi.exports(), f"ASI exports: {asi.exports()} (expected InitializeASI)")
    check(os.path.exists(INI), f"INI not found: {INI}")

    required = [os.path.basename(ASI), os.path.basename(INI)]
    if require_zip:
        required.append(os.path.basename(ZIP))
    if require_installer:
        required.append(os.path.basename(SETUP))
    if require_release or os.path.exists(SHA256SUMS):
        check_checksums(required)
    else:
        print(f"SKIP: {SHA256SUMS} not found; checksum checks skipped (generated by the release workflow)")

    if not os.path.exists(ZIP):
        if require_zip:
            check(False, f"zip not found: {ZIP}")
        else:
            print(f"SKIP: {ZIP} not found; zip checks skipped (built by the release workflow)")
    else:
        with zipfile.ZipFile(ZIP) as z:
            bad = z.testzip()
            check(bad is None, f"zip CRC failure: {bad}")
            names = set(z.namelist())
            for need in ("metal-gear-mc-diagonal-movement.asi", "metal-gear-mc-diagonal-movement.ini", "README.md",
                         "CHANGELOG.md", "THIRD_PARTY_NOTICES.md", "LICENSE"):
                check(need in names, f"zip is missing {need}")
            if "metal-gear-mc-diagonal-movement.asi" in names:
                check(hashlib.sha256(z.read("metal-gear-mc-diagonal-movement.asi")).hexdigest() == sha256_file(ASI),
                      "zip's metal-gear-mc-diagonal-movement.asi differs from dist/metal-gear-mc-diagonal-movement.asi")
            if os.path.exists(INI) and "metal-gear-mc-diagonal-movement.ini" in names:
                check(hashlib.sha256(z.read("metal-gear-mc-diagonal-movement.ini")).hexdigest() == sha256_file(INI),
                      "zip's metal-gear-mc-diagonal-movement.ini differs from dist/metal-gear-mc-diagonal-movement.ini")

    if not os.path.exists(SETUP):
        if require_installer:
            check(False, f"installer not found: {SETUP}")
        else:
            print(f"SKIP: {SETUP} not found; installer checks skipped (built by the release workflow)")
    else:
        with open(SETUP, "rb") as f:
            head = f.read(0x200)
        check(head[:2] == b"MZ" and b"PE\0\0" in head, f"installer is not a PE executable: {SETUP}")


def main():
    if os.path.exists(MG1):
        check_mg1()
    else:
        print(f"SKIP: {MG1} not found; mg1.dll layout checks skipped")
    check_package()
    print(f"smoke_check: {checks} checks, {failures} failures")
    return 0 if failures == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
