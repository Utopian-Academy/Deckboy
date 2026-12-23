#!/usr/bin/env python3
"""Does the app read a file or a number in a way that can end a show?

Two readers in the standard library do more than they say:

* std::filesystem::exists(path) THROWS when the path can't be looked up at
  all: a name the system calls too long, a folder nobody may read, a network
  drive that has gone. Nothing catches it, so Deckboy ends. Use
  deckboy::pathExists / folderExists (native/core/fs.hpp), or the form that
  takes a std::error_code.
* std::stod, stof, strtod, strtof and atof read "nan" and "inf" as numbers,
  and `v < -6 || v > 6` lets nan by. A remote's DECKEQ LOW nan reached the
  sound that way. Use the finite... ones (native/core/finite_number.hpp).

    python3 tools/audit_unsafe_reads.py
"""
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent

BLANK = re.compile(r'//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\\n])*"', re.S)
LOOKUP = re.compile(r'(?:\bstd::filesystem|\bdbfs|\bfs)::'
                    r'(exists|is_directory|is_regular_file|is_empty|file_size|last_write_time|'
                    r'create_directory|create_directories|remove|remove_all|rename|copy|copy_file|'
                    r'canonical|equivalent|space|directory_iterator|recursive_directory_iterator)\s*\(')
NUMBER = re.compile(r'\bstd::(stod|stof|strtod|strtof|atof)\s*\(')
HAS_CODE = re.compile(r'^\w*(ec|err|error|ignored|gone|exists|e|ce|code)\w*$', re.I)

# The app's own checks and the desk tools, which a person runs, not a show.
CHECKS = re.compile(r'app_smoke\.ipp$|app_cli_\w+\.ipp$')


def last_argument(text, at):
    """The last top-level argument of the call whose '(' ends at `at`."""
    depth, parts = 1, ['']
    while at < len(text) and depth:
        ch = text[at]
        depth += (ch in '([{') - (ch in ')]}')
        if depth == 1 and ch == ',':
            parts.append('')
        elif depth:
            parts[-1] += ch
        at += 1
    return parts[-1].strip(), len(parts)


def findings(text, numbers=True):
    """[(line, what)] in one file's text."""
    text = BLANK.sub(lambda m: re.sub(r'[^\n]', ' ', m.group(0)), text)
    out = []
    for m in LOOKUP.finditer(text):
        last, count = last_argument(text, m.end())
        if count > 1 and HAS_CODE.match(last):
            continue
        if not last:   # directory_iterator(), the end of a listing
            continue
        out.append((text.count('\n', 0, m.start()) + 1, m.group(1) + '() throws on a path it cannot look up'))
    for m in NUMBER.finditer(text) if numbers else ():
        out.append((text.count('\n', 0, m.start()) + 1, 'std::' + m.group(1) + '() reads "nan" and "inf"'))
    return out


def self_test():
    assert findings('if (fs::exists(p)) {}')
    assert findings('fs::exists(a / "b,c")')
    assert not findings('if (fs::exists(p, ec)) {}')
    assert not findings('// fs::exists(p)')
    assert findings('v = std::stod(text);')
    assert not findings('v = std::stod(text);', numbers=False)
    assert not findings('v = deckboy::core::utils::finiteStod(text);')


def main():
    self_test()
    bad = 0
    files = [p for p in (ROOT / 'native').rglob('*')
             if p.suffix in ('.ipp', '.cpp', '.hpp', '.inc', '.mm') and p.is_file()
             and 'third_party' not in p.parts and 'extras' not in p.parts and not CHECKS.search(p.name)]
    for path in sorted(files):
        name = path.relative_to(ROOT).as_posix()
        # The parsers in core and the Pi's Mini check for themselves.
        numbers = name.startswith('native/app/') or name == 'native/main.cpp'
        for line, what in findings(path.read_text(encoding='utf-8'), numbers):
            print(f'{name}:{line}: {what}')
            bad += 1
    if bad:
        print(f'{bad} to change: see the top of tools/audit_unsafe_reads.py')
        return 1
    print(f'ok: {len(files)} files read paths and numbers safely')
    return 0


if __name__ == '__main__':
    sys.exit(main())
