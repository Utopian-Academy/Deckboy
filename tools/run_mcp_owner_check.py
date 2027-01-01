#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
import pathlib,subprocess,sys,tempfile
with tempfile.TemporaryDirectory(prefix="deckboy-mcp-owner-") as root:
    subprocess.run([sys.argv[1],str(pathlib.Path(root)/"case")],check=True,timeout=15)
