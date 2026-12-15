#!/usr/bin/env python3
"""
Builds store-ready extension submission archives from E:/open-idm/extension/:
  1. OpenDM-Extension-Chrome-Edge-Store.zip (Chrome Web Store + Microsoft Edge Add-ons)
     - Strips local dev "key" and Firefox "browser_specific_settings".
  2. OpenDM-Extension-Firefox-AMO.zip (Mozilla Firefox Add-ons)
     - Strips "key", converts MV3 background to "scripts": ["background.js"], keeps gecko ID.
"""
import copy
import json
import os
import sys
import zipfile


def collect_extension_assets(ext_dir: str) -> list[tuple[str, str]]:
    assets: list[tuple[str, str]] = []
    for dirpath, dirnames, filenames in os.walk(ext_dir):
        dirnames[:] = sorted(d for d in dirnames if d not in ("__pycache__", ".git"))
        for fname in sorted(filenames):
            if fname in (".DS_Store", "Thumbs.db", "manifest.json"):
                continue
            full = os.path.join(dirpath, fname)
            arc = os.path.relpath(full, ext_dir).replace("\\", "/")
            assets.append((full, arc))
    return assets


def write_store_zip(out_zip: str, manifest_obj: dict, assets: list[tuple[str, str]]) -> None:
    os.makedirs(os.path.dirname(out_zip), exist_ok=True)
    mf_bytes = (json.dumps(manifest_obj, indent=2, ensure_ascii=False) + "\n").encode("utf-8")
    with zipfile.ZipFile(out_zip, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=9) as zf:
        zf.writestr("manifest.json", mf_bytes)
        for full, arc in assets:
            zf.write(full, arc)

    # Validate archive readability & JSON integrity
    with zipfile.ZipFile(out_zip, "r") as zf:
        names = set(zf.namelist())
        assert "manifest.json" in names
        parsed = json.loads(zf.read("manifest.json").decode("utf-8"))
        assert parsed.get("manifest_version") == 3
        for _, arc in assets:
            assert arc in names


def main() -> int:
    if len(sys.argv) != 3:
        print("Usage: package_store_extensions.py <repo_root> <output_store_dir>", file=sys.stderr)
        return 1

    repo_root = os.path.abspath(sys.argv[1])
    out_dir = os.path.abspath(sys.argv[2])
    ext_dir = os.path.join(repo_root, "extension")
    mf_path = os.path.join(ext_dir, "manifest.json")
    if not os.path.isfile(mf_path):
        raise FileNotFoundError(f"Missing {mf_path}")

    with open(mf_path, "r", encoding="utf-8") as f:
        base_mf = json.load(f)

    assets = collect_extension_assets(ext_dir)

    # 1. Chrome Web Store + Microsoft Edge Add-ons
    ce_mf = copy.deepcopy(base_mf)
    ce_mf.pop("key", None)
    ce_mf.pop("browser_specific_settings", None)
    ce_zip = os.path.join(out_dir, "OpenDM-Extension-Chrome-Edge-Store.zip")
    write_store_zip(ce_zip, ce_mf, assets)

    # 2. Firefox Add-ons (AMO)
    ff_mf = copy.deepcopy(base_mf)
    ff_mf.pop("key", None)
    ff_mf["background"] = {"scripts": ["background.js"]}
    ff_mf["browser_specific_settings"] = {
        "gecko": {
            "id": "opendm@local",
            "strict_min_version": "121.0"
        }
    }
    ff_zip = os.path.join(out_dir, "OpenDM-Extension-Firefox-AMO.zip")
    write_store_zip(ff_zip, ff_mf, assets)

    print(f"Store packages ready:\n  - {ce_zip} ({os.path.getsize(ce_zip)} B)\n  - {ff_zip} ({os.path.getsize(ff_zip)} B)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
