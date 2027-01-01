#!/usr/bin/env python3
"""Hidden real game locale fixture. Run only on isolated non-production machine."""
from pathlib import Path
import os
import subprocess
import sys

def catalogue(data, code):
    if code == "en":
        return {}
    out = {}
    fallback = ""
    for line in (data / "lang" / (code + ".tsv")).read_text(encoding="utf-8-sig").splitlines():
        if line.startswith("#fallback "):
            fallback = line.split(None, 1)[1]
        if not line.startswith("#") and "\t" in line:
            source, translated = line.split("\t", 1)
            if source and translated:
                out[source] = translated
    if fallback and fallback != code:
        # One-level fallback, just like Deckboy; do not recursively resolve.
        for line in (data / "lang" / (fallback + ".tsv")).read_text(encoding="utf-8-sig").splitlines():
            if not line.startswith("#") and "\t" in line:
                source, translated = line.split("\t", 1)
                if source and translated:
                    out.setdefault(source, translated)
    return out

def main():
    exe, data = Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve()
    proofdir = Path(sys.argv[3]).resolve() if len(sys.argv)>3 else None
    if proofdir:
        proofdir.mkdir(parents=True, exist_ok=True)
    env = dict(os.environ, SDL_VIDEODRIVER="offscreen", SDL_AUDIODRIVER="dummy")
    codes = sys.argv[4:] or ("en", "fr", "ar", "fa", "ckb", "hi", "lo", "vi")
    for code in codes:
        cat = catalogue(data, code)
        subtitle, preview = "The Shifting Realms", "private preview"
        if code != "en":
            assert subtitle in cat and preview in cat, f"{code}: Pix title absent from actual catalog"
            assert cat[subtitle] != subtitle or cat[preview] != preview, f"{code}: title untranslated"
        target = "UI_TITLE Pixellandia: " + cat.get(subtitle, subtitle) + " - " + cat.get(preview, preview)
        args = [str(exe), "--locale-test", "--lang", code, "--data-dir", str(data)]
        if proofdir:
            args += ["--proof", str(proofdir / (code + ".bmp"))]
        run = subprocess.run(args,
                             env=env, capture_output=True, encoding="utf-8", timeout=15)
        assert run.returncode == 0, (code, run.stdout, run.stderr)
        assert target in run.stdout.splitlines(), (code, target, run.stdout)
        assert f"PASS Pixellandia locale {code}" in run.stdout, (code, run.stdout)
        shaping = next(line for line in run.stdout.splitlines() if line.startswith("SHAPING ")).split()
        if code in ("ar", "fa", "ckb", "hi", "lo"):
            assert int(shaping[1].split(".")[0]) > 0, (code, shaping)
            if code in ("ar", "fa", "ckb"):
                assert int(shaping[2]) > 0, (code, shaping)
        print(f"PASS actual {code} catalog title, shaped all registered keys, visible pixels; HarfBuzz {shaping[1]}, itemised {shaping[2]}")
    for invalid in ("../unknown","zzzz-not-lang"):
        bad = subprocess.run([str(exe), "--locale-test", "--lang", invalid, "--data-dir", str(data)],
                             env=env, capture_output=True, encoding="utf-8", timeout=5)
        assert bad.returncode == 2 and "Unable to load interface language" in bad.stderr
    print("PASS unknown and unsafe language rejected before SDL")

if __name__ == "__main__":
    main()
