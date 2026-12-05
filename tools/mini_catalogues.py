"""Deckboy Mini's language catalogues: only the lines Mini says.

The desk's catalogues are 17 MB, more than the whole of a Mini download, and
Mini says about a hundred things. This writes, for each language, a copy of
data/lang/<code>.tsv holding its #name/#english header and the lines whose
English is one of Mini's (audit_i18n.mini_strings and its help pages), into
<out>/lang. The packagers call it beside the fonts they copy.

    py -3 tools/mini_catalogues.py <stage>/data
"""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
import audit_i18n  # noqa: E402


def mini_keys():
    keys = set(audit_i18n.mini_strings())
    for s, where in audit_i18n.spoken_strings().items():
        if where.startswith("native/mini/"):
            keys.add(s)
    return keys


def main():
    if len(sys.argv) != 2:
        print(__doc__)
        return 2
    out = os.path.join(sys.argv[1], "lang")
    os.makedirs(out, exist_ok=True)
    keys = mini_keys()
    src = os.path.join(ROOT, "data", "lang")
    total_in = total_out = 0
    for name in sorted(os.listdir(src)):
        if not name.endswith(".tsv"):
            continue
        kept = []
        with open(os.path.join(src, name), encoding="utf-8") as f:
            for line in f:
                total_in += len(line.encode("utf-8"))
                if line.startswith("#name") or line.startswith("#english"):
                    kept.append(line)
                    continue
                if line.startswith("#") or "\t" not in line:
                    continue
                if line.split("\t", 1)[0] in keys:
                    kept.append(line)
        with open(os.path.join(out, name), "w", encoding="utf-8", newline="\n") as f:
            f.writelines(kept)
        total_out += sum(len(l.encode("utf-8")) for l in kept)
    print("mini catalogues: %d strings, %.1f MB -> %.0f KB in %s"
          % (len(keys), total_in / 1e6, total_out / 1e3, out))
    return 0


if __name__ == "__main__":
    sys.exit(main())
