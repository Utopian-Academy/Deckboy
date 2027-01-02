"""Are two Windows builds the same program? For carrying a test result from one to the other.

    python tools/compare_builds.py <folder A> <folder B> [--out report.txt]

Each folder is an unpacked zip or an installed Deckboy. Every file is compared by SHA256. Two compilations of the
same source never give the same .exe: the linker writes in the time and a new identity number, and Deckboy writes in
the day. So a program that differs is compared again with exactly those marks blanked:

    the times in the PE header, its export, resource and debug tables; the file's checksum; the debug records and
    what they point to (the PDB's identity and path); a signature; and the text of the build day.

Everything else has to be the same byte for byte. The last line is the verdict, and the exit code is 0 only for SAME.
"""
import argparse
import hashlib
from pathlib import Path
import re
import struct
import sys

DAY = re.compile(rb"(Jan|Feb|Mar|Apr|May|Jun|Jul|Aug|Sep|Oct|Nov|Dec) [ 0-3]\d 20\d\d")


def blank(data):
    """The program with the marks every build gets of its own blanked; None if it is not a PE file."""
    if len(data) < 0x40 or data[:2] != b"MZ":
        return None
    pe = struct.unpack_from("<I", data, 0x3C)[0]
    if data[pe:pe + 4] != b"PE\0\0":
        return None
    out = bytearray(data)
    sections, opt_size = struct.unpack_from("<H", data, pe + 6)[0], struct.unpack_from("<H", data, pe + 20)[0]
    opt = pe + 24
    plus = struct.unpack_from("<H", data, opt)[0] == 0x20B
    dirs = opt + (112 if plus else 96)
    count = struct.unpack_from("<I", data, dirs - 4)[0]
    table = opt + opt_size
    ranges = []
    for i in range(sections):
        at = table + 40 * i
        vsize, va, rsize, raw = struct.unpack_from("<IIII", data, at + 8)
        ranges.append((va, max(vsize, rsize), raw, rsize))

    def where(rva):
        for va, size, raw, rsize in ranges:
            if va <= rva < va + size and rva - va < rsize:
                return raw + rva - va
        return None

    def zero(at, size):
        out[at:at + size] = bytes(size)

    zero(pe + 8, 4)          # time
    zero(opt + 64, 4)        # checksum
    entry = lambda n: struct.unpack_from("<II", data, dirs + 8 * n) if n < count else (0, 0)
    for n in (0, 2):         # export and resource tables carry a time of their own
        rva, size = entry(n)
        at = where(rva) if rva else None
        if at is not None:
            zero(at + 4, 4)
    sig, sig_size = entry(4)
    if sig:                  # a signature lies past the sections, by file position
        zero(dirs + 32, 8)
        del out[sig:sig + sig_size]
    rva, size = entry(6)
    at = where(rva) if rva else None
    if at is not None:
        for d in range(at, at + size, 28):
            length, raw = struct.unpack_from("<I", data, d + 16)[0], struct.unpack_from("<I", data, d + 24)[0]
            zero(d, 28)
            if raw and raw + length <= len(out):
                zero(raw, length)
    return DAY.sub(b"BUILD DAY..", bytes(out))


def same_text(a, b):
    """Text whose only difference is a build day or the end of its lines."""
    if b"\0" in a[:4096] or b"\0" in b[:4096]:
        return False
    norm = lambda d: DAY.sub(b"BUILD DAY..", d.replace(b"\r\n", b"\n"))
    return norm(a) == norm(b)


def compare(a, b):
    files = lambda root: {str(p.relative_to(root)).replace("\\", "/"): p for p in sorted(root.rglob("*")) if p.is_file()}
    left, right = files(a), files(b)
    groups = {"same": [], "stamp": [], "different": [], "skipped": []}
    for name in sorted(set(left) | set(right)):
        if name not in left or name not in right:
            groups["different"].append((name, "only in " + ("B" if name not in left else "A")))
            continue
        x, y = left[name].read_bytes(), right[name].read_bytes()
        hashes = hashlib.sha256(x).hexdigest()[:16] + " " + hashlib.sha256(y).hexdigest()[:16]
        if x == y:
            groups["same"].append((name, hashes[:16]))
        elif name.lower().endswith(".pdb"):
            groups["skipped"].append((name, "names for the crash log, not run; " + hashes))
        elif re.fullmatch(r"unins\d+\.(dat|exe|msg)", Path(name).name.lower()):
            groups["skipped"].append((name, "the installer's own record of this install; " + hashes))
        else:
            p, q = blank(x), blank(y)
            if p is not None and q is not None and p == q or same_text(x, y):
                groups["stamp"].append((name, hashes))
            else:
                note = hashes
                if p is not None and q is not None:
                    note += ", %d bytes differ with the marks blanked" % (
                        abs(len(p) - len(q)) + sum(m != n for m, n in zip(p, q)))
                groups["different"].append((name, note))
    return groups


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("a", type=Path)
    ap.add_argument("b", type=Path)
    ap.add_argument("--out", type=Path)
    args = ap.parse_args()
    for folder in (args.a, args.b):
        if not folder.is_dir():
            ap.error("not a folder: %s" % folder)
    groups = compare(args.a, args.b)
    lines = []
    for key, title in (("different", "DIFFERENT"), ("stamp", "THE SAME BUT FOR ITS BUILD MARKS"),
                       ("skipped", "NOT COMPARED"), ("same", "THE SAME, BYTE FOR BYTE")):
        lines.append("%s: %d" % (title, len(groups[key])))
        lines += ["  %s  %s" % (name, note) for name, note in groups[key]]
    total = sum(len(g) for g in groups.values())
    ok = not groups["different"] and total > len(groups["skipped"])
    lines.append("VERDICT: %s (%d files: %d identical, %d with only build marks, %d different, %d not compared)" % (
        "SAME" if ok else "NOT THE SAME", total, len(groups["same"]), len(groups["stamp"]),
        len(groups["different"]), len(groups["skipped"])))
    text = "\n".join(lines)
    if args.out:
        args.out.write_text(text + "\n", encoding="utf8")
        print(lines[-1])
    else:
        print(text)
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
