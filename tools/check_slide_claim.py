#!/usr/bin/env python3
"""A slide file that claims a part of nearly 4 GB does not get the memory.

Builds two small .pptx files, one honest and one whose index lies about a
part's size, and reads both with Deckboy --pptx-notes. (Linux and Mac)

    python3 tools/check_slide_claim.py --exe PATH
"""
import argparse
import os
import struct
import sys
import tempfile
import zipfile

NOTES = ('<p:notes><p:sp><p:nvSpPr><p:nvPr><p:ph type="body" idx="1"/></p:nvPr></p:nvSpPr><p:txBody>'
         '<a:p><a:r><a:t>Hello from the notes</a:t></a:r></a:p></p:txBody></p:sp></p:notes>')
RELS = ('<Relationships><Relationship Id="r1" Type="http://x/relationships/notesSlide" '
        'Target="../notesSlides/notesSlide1.xml"/></Relationships>')


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--exe", required=True)
    exe = os.path.abspath(parser.parse_args().exe)
    if sys.platform == "win32":
        print("SKIP: peak memory is read the Unix way")
        return 0
    work = tempfile.mkdtemp(prefix="slide-claim-")
    honest = os.path.join(work, "honest.pptx")
    with zipfile.ZipFile(honest, "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr("ppt/slides/slide1.xml", "<p:sld><p:cSld/></p:sld>")
        z.writestr("ppt/slides/_rels/slide1.xml.rels", RELS)
        z.writestr("ppt/notesSlides/notesSlide1.xml", NOTES)
    with open(honest, "rb") as f:
        data = bytearray(f.read())
    at = data.index(b"PK\x01\x02")
    while data[at:at + 4] == b"PK\x01\x02":
        name, extra, comment = struct.unpack_from("<HHH", data, at + 28)
        if data[at + 46:at + 46 + name].endswith(b"notesSlide1.xml"):
            struct.pack_into("<I", data, at + 24, 0xF0000000)
        at += 46 + name + extra + comment
    lying = os.path.join(work, "lying.pptx")
    with open(lying, "wb") as f:
        f.write(data)

    def read(path):
        out = os.path.join(work, "out.txt")
        child = os.fork()
        if child == 0:
            fd = os.open(out, os.O_WRONLY | os.O_CREAT | os.O_TRUNC)
            os.dup2(fd, 1)
            os.execv(exe, [exe, "--pptx-notes", path, "3"])
        _, status, usage = os.wait4(child, 0)
        megabytes = usage.ru_maxrss / (1024 * 1024 if sys.platform == "darwin" else 1024)
        with open(out, encoding="utf-8", errors="replace") as f:
            return f.read(), megabytes, os.WIFEXITED(status)

    failures = 0
    text, normal, _ = read(honest)
    _, claimed, ended = read(lying)
    for ok, label in (("Hello from the notes" in text, "the honest deck's notes are read"),
                      (ended and claimed < normal + 200,
                       f"the lying one costs no more memory ({claimed:.0f} MB beside {normal:.0f} MB)")):
        failures += not ok
        print(("ok   " if ok else "FAIL ") + label)
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
