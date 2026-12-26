"""python -m geckokit.fetch: see geckokit/fetch/__init__.py."""
import json
import sys
from pathlib import Path

import geckokit.fetch
from geckokit.fetch import content_hash, fetch, size_of


def main():
    args = sys.argv[1:]
    if not args or args[0].startswith("--"):
        sys.exit(geckokit.fetch.__doc__)
    check, pin = "--check" in args, "--pin" in args
    args = [arg for arg in args if arg not in ("--check", "--pin")]
    manifest_path = Path(args[0]).resolve()
    root = manifest_path.parent
    manifest = json.loads(manifest_path.read_text())
    names = args[1:] or list(manifest)
    unknown = [name for name in names if name not in manifest]
    if unknown:
        sys.exit(f"not in {manifest_path.name}: {unknown}")
    if pin:
        for name in names:
            path = root / name
            files, size = size_of(path)
            manifest[name].update(sha256=content_hash(path), **({} if path.is_file() else {"files": files,
                                                                                         "bytes": size}))
        manifest_path.write_text(json.dumps(manifest, indent=2, ensure_ascii=False) + "\n")
        print(f"ok: {len(names)} pinned in {manifest_path.name}")
        return
    state_path = root / "build" / "third-party.json"
    state = json.loads(state_path.read_text()) if state_path.exists() else {}
    wrong = []
    for name in names:
        entry, path = manifest[name], root / name
        if not path.exists():
            state[name] = fetch(root, name, entry)
        elif check or state.get(name) != entry.get("sha256") or not entry.get("sha256"):
            state[name] = content_hash(path)
            if entry.get("sha256") and state[name] != entry["sha256"]:
                wrong.append(name)
                del state[name]
        state_path.parent.mkdir(parents=True, exist_ok=True)
        state_path.write_text(json.dumps(state, indent=1) + "\n")
    if wrong:
        sys.exit(f"not what is pinned: {', '.join(wrong)} (remove them and fetch them again, or --pin them)")


main()
