#!/usr/bin/env python3
"""Does any else-if chain come near the depth at which MSVC stops?

MSVC counts every `else if` as one more block inside the last, and refuses the
file at about 128 (C1061: "blocks nested too deeply"). gcc and clang don't
mind, so a branch added to a long chain (the settings clicks, the show file's
scalars) builds everywhere but Windows, which says so an hour later. This
counts the same way and says so at once.

    python3 tools/audit_nesting.py

The cure is to move some branches into the next function of the chain, as
handleSettingsClick already does with Part2 and Part3.
"""
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
# 124 builds, 126 does not (GitHub's Windows runners, December 2026).
LIMIT = 124

BLANK = re.compile(r'//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])+\'', re.S)
TOKEN = re.compile(r'\n|\{|\}')
ELSE = re.compile(r'\s*else\b')


def deepest(text):
    """(depth, line) of the deepest block, an else counting as one more."""
    text = BLANK.sub(lambda m: re.sub(r'[^\n]', ' ', m.group(0)), text)
    best, line = (0, 0), 1
    links = [0]    # per open brace: how many elses its present chain has
    depth = 0
    for m in TOKEN.finditer(text):
        if m.group(0) == '\n':
            line += 1
            continue
        if m.group(0) == '{':
            links.append(0)
            depth += 1
        else:
            if len(links) > 1:
                depth -= 1 + links.pop()
            if ELSE.match(text, m.end()):
                links[-1] += 1
                depth += 1
            else:
                depth -= links[-1]
                links[-1] = 0
        if depth > best[0]:
            best = (depth, line)
    return best


def self_test():
    chain = 'void f() {\n  if (a) {\n  }' + ' else if (b) {\n  }' * 10 + '\n}\n'
    assert deepest(chain)[0] == 12, deepest(chain)
    assert deepest('void f() { if (a) { } if (b) { } }')[0] == 2
    assert deepest('void f() { g("}} else {{"); /* { */ }')[0] == 1


def main():
    self_test()
    found = []
    for path in sorted((ROOT / 'native').rglob('*')):
        if path.suffix in ('.ipp', '.cpp', '.hpp', '.inc', '.mm') and path.is_file():
            found.append((*deepest(path.read_text(encoding='utf-8')), path.relative_to(ROOT).as_posix()))
    found.sort(reverse=True)
    bad = [f for f in found if f[0] > LIMIT]
    for depth, line, name in bad:
        print(f'{name}:{line}: {depth} blocks deep; MSVC stops at about 125. '
              'Move some branches into the next function of the chain.')
    if bad:
        return 1
    print(f'ok: the deepest is {found[0][0]} of {LIMIT}, {found[0][2]}:{found[0][1]}')
    return 0


if __name__ == '__main__':
    sys.exit(main())
