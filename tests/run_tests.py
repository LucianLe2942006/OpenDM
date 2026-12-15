#!/usr/bin/env python3
"""Run OpenDM automated tests for both x64 and x86 architectures."""
import os
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def run_arch(arch: str, base_url: str, hashes: list[str]) -> None:
    test_exe = os.path.join(ROOT, "build", arch, "OpenDMTests.exe")
    host_exe = os.path.join(ROOT, "build", arch, "OpenDMHost.exe")
    if not os.path.exists(test_exe):
        raise FileNotFoundError(f"Missing {test_exe}")

    work_dir = tempfile.mkdtemp(prefix=f"opendm_test_{arch}_")
    try:
        print(f"\n=== Running {arch} test suite ===")
        cmd = [test_exe, base_url, *hashes, work_dir, host_exe]
        res = subprocess.run(cmd, check=False)
        if res.returncode != 0:
            raise RuntimeError(f"{arch} tests failed with exit code {res.returncode}")
    finally:
        shutil.rmtree(work_dir, ignore_errors=True)


def main() -> int:
    arches = sys.argv[1:] if len(sys.argv) > 1 else ["x64", "x86"]
    server_script = os.path.join(ROOT, "tests", "test_server.py")
    srv = subprocess.Popen(
        [sys.executable, server_script],
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
    )
    try:
        ready_line = srv.stdout.readline().strip()
        if not ready_line.startswith("READY "):
            err = srv.stderr.read()
            raise RuntimeError(f"Test server failed to start: {ready_line}\n{err}")
        parts = ready_line.split()
        port = int(parts[1])
        hashes = parts[2:6]
        base_url = f"http://127.0.0.1:{port}"
        print(f"Test server listening on {base_url}")

        for arch in arches:
            run_arch(arch, base_url, hashes)
        print("\nALL ARCHITECTURES PASSED!")
        return 0
    finally:
        srv.terminate()
        try:
            srv.wait(timeout=3)
        except subprocess.TimeoutExpired:
            srv.kill()


if __name__ == "__main__":
    raise SystemExit(main())
