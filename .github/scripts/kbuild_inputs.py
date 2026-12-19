"""Reuse a Kbuild tree only for edits to existing translation units."""
import json
import os
from pathlib import Path
import shutil
import subprocess

out = Path("out")
manifest = out / ".source-inputs.json"
entries = subprocess.check_output(["git", "ls-files", "-s", "-z"]).split(b"\0")
current = {}
for entry in entries:
    if entry:
        mode_hash, name = entry.split(b"\t", 1)
        current[os.fsdecode(name)] = mode_hash.decode()

old = json.loads(manifest.read_text()) if manifest.is_file() else {}
changed = {k for k in current if old.get(k) != current[k]}
eligible = old.keys() == current.keys() and all(
    k.endswith((".c", ".dts", ".dtsi")) and
    current[k].startswith("100644 ") and old[k].startswith("100644 ")
    for k in changed
)
if eligible:
    # Checkout gives even unchanged files fresh mtimes. Only backdate
    # tracked inputs proven identical to the cached tree by Git blob ID.
    for name in current.keys() - changed:
        os.utime(name, (946684800, 946684800), follow_symlinks=False)
    print("Incremental build, changed files:", sorted(changed))
else:
    print("Clean build: no compatible Kbuild tree")
    if out.exists():
        shutil.rmtree(out)
    out.mkdir()
manifest.write_text(json.dumps(current, sort_keys=True))
