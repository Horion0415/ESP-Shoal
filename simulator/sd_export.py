# SPDX-License-Identifier: Apache-2.0
"""Export a checked aquarium pack without replacing another tank or its saves."""

import shutil
import subprocess
import tempfile
from pathlib import Path


def export_pack(source, target, checker, export_root):
    source = Path(source).resolve()
    if not (source / "pack.bin").is_file():
        raise ValueError("Select an aquarium pack containing pack.bin to export to microSD.")
    dest = Path(target).expanduser() if target else export_root / "sdcard/shoal"
    if dest.is_symlink():
        raise ValueError("Choose a new or empty destination directory.")
    dest = dest.resolve()
    if dest == source or source in dest.parents or dest in source.parents:
        raise ValueError("Choose a destination outside the source pack.")
    new_snapshot = not target and dest.exists()
    if not new_snapshot and dest.exists() and (not dest.is_dir() or any(dest.iterdir())):
        raise ValueError("The destination contains files. Choose a new or empty directory.")

    def exclude_local_files(directory, names):
        ignored = []
        for name in names:
            key = name.casefold()
            if key in {"aquarium.sav", "aquarium.tmp", "aquarium.bak"}:
                ignored.append(name)
            elif Path(directory) == source and key in {"save", ".shoal-sync"}:
                ignored.append(name)
            elif (Path(directory) / name).is_symlink():
                raise ValueError(f"Pack entries must be local files: {name}")
        return ignored

    parent = export_root if new_snapshot else dest.parent
    parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix=".shoal-export-", dir=parent) as tmp:
        staged = Path(tmp) / "shoal"
        shutil.copytree(source, staged, ignore=exclude_local_files)
        subprocess.run([checker], cwd=staged, check=True)
        total = sum(p.stat().st_size for p in staged.rglob("*") if p.is_file())
        if new_snapshot:
            dest = Path(tempfile.mkdtemp(prefix="sdcard-", dir=parent)) / "shoal"
        if dest.exists():
            dest.rmdir()  # Only an empty directory can be replaced.
        staged.rename(dest)
    return dest, total
