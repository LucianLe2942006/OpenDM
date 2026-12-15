#!/usr/bin/env python3
"""
Packs clean-room OpenDM distribution files into a binary RCDATA payload for the native installer.

Format (little-endian):
  8 bytes: b"ODMPKG01"
  uint32:  entry_count
  For each entry:
    uint32: path_utf8_len
    bytes:  relative_path_utf8 (using Windows backslashes)
    uint32: data_len
    bytes:  file_contents
"""
import os
import struct
import sys


def main() -> int:
    if len(sys.argv) != 4:
        print("Usage: pack_installer_payload.py <repo_root> <arch_build_dir> <output_bin>", file=sys.stderr)
        return 1

    repo_root = os.path.abspath(sys.argv[1])
    build_dir = os.path.abspath(sys.argv[2])
    out_bin = os.path.abspath(sys.argv[3])

    entries: list[tuple[str, str]] = [
        ("OpenDM.exe", os.path.join(build_dir, "OpenDM.exe")),
        ("OpenDMHost.exe", os.path.join(build_dir, "OpenDMHost.exe")),
        ("NOTICE.md", os.path.join(repo_root, "NOTICE.md")),
        (r"scripts\install-browser-integration.ps1",
         os.path.join(repo_root, "scripts", "install-browser-integration.ps1")),
    ]

    ext_root = os.path.join(repo_root, "extension")
    if not os.path.isdir(ext_root):
        raise FileNotFoundError(f"Missing extension directory: {ext_root}")

    for dirpath, dirnames, filenames in os.walk(ext_root):
        dirnames[:] = sorted(d for d in dirnames if d not in ("__pycache__", ".git"))
        for fname in sorted(filenames):
            if fname in (".DS_Store", "Thumbs.db"):
                continue
            full = os.path.join(dirpath, fname)
            rel = os.path.relpath(full, repo_root).replace("/", "\\")
            entries.append((rel, full))

    # Deduplicate and validate all source files
    seen = set()
    packed_blobs: list[bytes] = []
    total_raw_bytes = 0
    for rel_path, src_path in entries:
        key = rel_path.lower()
        if key in seen:
            continue
        seen.add(key)
        if not os.path.isfile(src_path):
            raise FileNotFoundError(f"Required payload file missing: {src_path}")
        with open(src_path, "rb") as f:
            data = f.read()
        rel_bytes = rel_path.encode("utf-8")
        packed_blobs.append(struct.pack("<I", len(rel_bytes)) + rel_bytes + struct.pack("<I", len(data)) + data)
        total_raw_bytes += len(data)

    os.makedirs(os.path.dirname(out_bin), exist_ok=True)
    with open(out_bin, "wb") as out:
        out.write(b"ODMPKG01")
        out.write(struct.pack("<I", len(packed_blobs)))
        for blob in packed_blobs:
            out.write(blob)

    print(f"Packed {len(packed_blobs)} files ({total_raw_bytes} bytes raw) -> {out_bin}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
