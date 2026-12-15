"""
A Phoenix checkout's zone mob data the way its map server sees it: data/zones/<zone>/mobs.yaml with each module data
folder's zones/<zone>/mobs.yaml applied on top, in modules/init.txt order, as an RFC 7386 merge patch (maps merge,
null deletes, anything else replaces whole).

The module data folders follow src/map/data/yaml/merge.cpp (getDataModulePaths): an init.txt entry with a "data"
component is its own folder (era/data -> modules/era/data, era/data/wotg -> modules/era/data/wotg); any other entry
stands for its module's data folder (phoenix/cpp -> modules/phoenix/data). A folder is used once, where it first
appears. The server reads the base file first, so a zone with only module overlays and no data/zones/<zone>/mobs.yaml
is not loaded, and is not listed here either.

Used by gen_mobresist.py and phoenix_mobs.py. Needs PyYAML.
"""
import pathlib
import subprocess

import yaml

Loader = getattr(yaml, 'CSafeLoader', yaml.SafeLoader)


def load(path):
    with open(path, encoding='utf-8') as f:
        return yaml.load(f, Loader=Loader) or {}


def merge(base, patch):
    """RFC 7386 merge patch."""
    if not isinstance(patch, dict):
        return patch
    out = dict(base) if isinstance(base, dict) else {}
    for k, v in patch.items():
        if v is None:
            out.pop(k, None)
        else:
            out[k] = merge(out.get(k), v)
    return out


def init_entries(root):
    """modules/init.txt entries, in order. As the server reads them: a line is trimmed, and blank lines and lines
    starting with '#' are dropped."""
    path = pathlib.Path(root) / 'modules' / 'init.txt'
    if not path.exists():
        return []
    out = []
    for line in path.read_text(encoding='utf-8').splitlines():
        line = line.strip()
        if line and not line.startswith('#'):
            out.append(line)
    return out


def data_roots(entries):
    """The module data folders (relative to modules/) the server patches with, in order, each once."""
    out = []
    for entry in entries:
        parts = pathlib.PurePosixPath(entry.replace('\\', '/')).parts
        if not parts:
            continue
        folder = '/'.join(parts) if 'data' in parts else parts[0] + '/data'
        if folder not in out:
            out.append(folder)
    return out


def zone_doc(root, folder, roots=None):
    """One zone's mobs.yaml with the module overlays applied."""
    root = pathlib.Path(root)
    base = root / 'data' / 'zones' / folder / 'mobs.yaml'
    doc = load(base) if base.exists() else {}
    for data in data_roots(init_entries(root)) if roots is None else roots:
        overlay = root / 'modules' / data / 'zones' / folder / 'mobs.yaml'
        if overlay.is_file():
            doc = merge(doc, load(overlay))
    return doc


def zone_ids(root):
    return {k: int(v) for k, v in (load(pathlib.Path(root) / 'data' / 'enums' / 'zone.yaml').get('values') or {}).items()}


def zones(root):
    """(zone id, folder, merged doc) for every data/zones folder with a mobs.yaml, in folder order."""
    root = pathlib.Path(root)
    ids = zone_ids(root)
    roots = data_roots(init_entries(root))
    for path in sorted((root / 'data' / 'zones').glob('*/mobs.yaml')):
        folder = path.parent.name
        if folder not in ids:
            raise SystemExit(f'{path}: folder {folder} is not in data/enums/zone.yaml')
        yield ids[folder], folder, zone_doc(root, folder, roots)


def commit_of(root):
    """The checkout's commit, for generated files' headers."""
    try:
        return subprocess.check_output(['git', '-C', str(root), 'rev-parse', 'HEAD'], text=True).strip()
    except (OSError, subprocess.CalledProcessError):
        return 'unknown'
