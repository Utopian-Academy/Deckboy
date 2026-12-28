#!/usr/bin/env python3
"""Run the original native SDL fixture with a unique test-owned room prefix."""
from pathlib import Path
import subprocess
import sys
import tempfile

def main():
    exe, data = Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve()
    # The native fixture insists on an empty room path. Do not delete or
    # overwrite an existing user path to make repeated CTest runs pass.
    with tempfile.TemporaryDirectory(prefix="pixellandia-sdl-") as folder:
        prefix = Path(folder) / "proof"
        run = subprocess.run([str(exe), "--self-test", str(prefix), "--data-dir", str(data)],
                             timeout=60)
        return run.returncode

if __name__ == "__main__":
    raise SystemExit(main())
