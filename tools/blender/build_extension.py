#!/usr/bin/env python3
"""Build an installable Blender extension without including caches or tests."""
from pathlib import Path
from zipfile import ZipFile, ZIP_DEFLATED
import tomllib

root = Path(__file__).resolve().parent
source = root/'haki_editor'
version = tomllib.loads((source/'blender_manifest.toml').read_text())['version']
destination = root/'dist'/f'haki_editor-{version}.zip'
destination.parent.mkdir(parents=True,exist_ok=True)
with ZipFile(destination,'w',ZIP_DEFLATED) as archive:
    for name in ('blender_manifest.toml','__init__.py','editor.py','metadata.py','processes.py'):
        archive.write(source/name,name)
print(destination)
