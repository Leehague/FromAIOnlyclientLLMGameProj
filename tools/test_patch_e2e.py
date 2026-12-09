"""
End-to-End Local HTTP Verification for Read-Only Hot-Patching & Update Notice (Shipping Build).

Tests all 3 scenarios against the real compiled Shipping binary (dist/JangbaekRPG/JangbaekRPG.exe):
  1. Offline / unreachable manifest server -> fast fallback to base data.pak + assets.pak
  2. Live Read-Only hot-patch (data_patch.pak + 1-file delta assets_patch.pak) ->
     SHA-256 + JBPK/AEAD verification, atomic install under patches/, overlay VFS mount,
     zero mutation of base .pak files, and cache hit (no re-download) on 2nd launch
  3. Outdated client (min_client_version=0.2.0 > 0.1.0) -> skips incompatible hot-patch,
     activates client_update=REQUIRED for Lobby Update Notice modal
"""
from __future__ import annotations

import functools
import hashlib
import http.server
import json
import shutil
import socket
import socketserver
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path
from typing import Tuple


class _QuietHandler(http.server.SimpleHTTPRequestHandler):
    def log_message(self, format: str, *args) -> None:
        pass


class _ReusableTCPServer(socketserver.ThreadingMixIn, socketserver.TCPServer):
    allow_reuse_address = True
    daemon_threads = True


def _sha256_file(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def _find_free_port() -> int:
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as s:
        s.bind(("127.0.0.1", 0))
        return int(s.getsockname()[1])


def _run_shipping_until_initialized(exe_path: Path, cwd: Path, manifest_url: str, timeout_sec: float = 12.0) -> Tuple[str, float]:
    t0 = time.monotonic()
    proc = subprocess.Popen(
        [str(exe_path), "--manifest-url", manifest_url],
        cwd=str(cwd),
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
        encoding="utf-8",
        errors="replace",
    )
    lines = []
    assert proc.stdout is not None
    deadline = t0 + timeout_sec
    initialized = False

    def _reader() -> None:
        nonlocal initialized
        for line in proc.stdout:
            lines.append(line)
            if "[GameManager] Initialized: UIManager" in line:
                initialized = True
                break

    th = threading.Thread(target=_reader, daemon=True)
    th.start()
    while time.monotonic() < deadline:
        if initialized or proc.poll() is not None:
            break
        time.sleep(0.05)

    if proc.poll() is None:
        proc.terminate()
        try:
            proc.wait(timeout=3.0)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait(timeout=2.0)
    th.join(timeout=1.0)
    elapsed = time.monotonic() - t0
    return "".join(lines), elapsed


def main() -> int:
    if hasattr(sys.stdout, "reconfigure"):
        try:
            sys.stdout.reconfigure(encoding="utf-8")
        except Exception:
            pass

    root = Path(__file__).resolve().parent.parent
    dist_dir = root / "dist" / "JangbaekRPG"
    ship_exe = dist_dir / "JangbaekRPG.exe"
    if not ship_exe.exists() or not (dist_dir / "data.pak").exists() or not (dist_dir / "assets.pak").exists():
        print(f"[PatchE2E] FAIL: Shipping bundle missing at {dist_dir}. Run build.ps1 -Shipping first.", file=sys.stderr)
        return 1

    with tempfile.TemporaryDirectory(prefix="jangbaek_patch_e2e_") as tmp_str:
        tmp = Path(tmp_str)
        srv_dir = tmp / "server"
        srv_dir.mkdir(parents=True, exist_ok=True)

        # ------------------------------------------------------------------
        # Scenario 1: Offline / Unreachable Server Fallback
        # ------------------------------------------------------------------
        dead_port = _find_free_port()
        s1_dir = tmp / "client_s1"
        shutil.copytree(dist_dir, s1_dir)
        out1, dt1 = _run_shipping_until_initialized(
            s1_dir / "JangbaekRPG.exe", s1_dir, f"http://127.0.0.1:{dead_port}/manifest.json"
        )
        assert "[PatchClient] Manifest fetch skipped/offline:" in out1, f"Scenario 1 missing offline log:\n{out1}"
        assert "data_patch=OFF, assets_patch=OFF, client_update=NONE" in out1, f"Scenario 1 bad VFS log:\n{out1}"
        assert "[GameManager] Initialized: UIManager" in out1, f"Scenario 1 did not finish init:\n{out1}"
        print(f"[PatchE2E] Scenario 1 (Offline Fallback) PASS ({dt1:.2f}s)")

        # Start local HTTP server for Scenarios 2 & 3
        port = _find_free_port()
        handler = functools.partial(_QuietHandler, directory=str(srv_dir))
        httpd = _ReusableTCPServer(("127.0.0.1", port), handler)
        srv_thread = threading.Thread(target=httpd.serve_forever, daemon=True)
        srv_thread.start()
        base_url = f"http://127.0.0.1:{port}"

        try:
            # ------------------------------------------------------------------
            # Scenario 2: Compatible Data + Delta Asset Hot-Patch + Cache Hit
            # ------------------------------------------------------------------
            subprocess.run(
                [
                    sys.executable,
                    str(root / "tools" / "pack_release.py"),
                    "--patch-out", str(srv_dir),
                    "--base-url", base_url,
                    "--client-version", "0.1.0",
                    "--data-patch-version", "0.1.0-d2",
                    "--assets-patch-version", "0.1.0-a1",
                    "--include-assets", "assets/tiles/tile_00_grass.png",
                    "--data-notes", "테스트 데이터 핫패치",
                    "--assets-notes", "테스트 타일 차분 패치",
                ],
                check=True,
                capture_output=True,
                text=True,
                encoding="utf-8",
            )

            s2_dir = tmp / "client_s2"
            shutil.copytree(dist_dir, s2_dir)
            base_data_sha = _sha256_file(s2_dir / "data.pak")
            base_assets_sha = _sha256_file(s2_dir / "assets.pak")

            out2, dt2 = _run_shipping_until_initialized(
                s2_dir / "JangbaekRPG.exe", s2_dir, f"{base_url}/manifest.json"
            )
            assert "[PatchClient] Installed data_patch.pak v0.1.0-d2" in out2, f"Scenario 2 missing data install:\n{out2}"
            assert "[PatchClient] Installed assets_patch.pak v0.1.0-a1" in out2, f"Scenario 2 missing assets install:\n{out2}"
            assert "data_patch=ON, assets_patch=ON, client_update=NONE" in out2, f"Scenario 2 overlay mount failed:\n{out2}"
            assert "[GameManager] Initialized: UIManager" in out2, f"Scenario 2 did not finish init:\n{out2}"
            assert _sha256_file(s2_dir / "data.pak") == base_data_sha, "Base data.pak was mutated!"
            assert _sha256_file(s2_dir / "assets.pak") == base_assets_sha, "Base assets.pak was mutated!"

            inst = json.loads((s2_dir / "patches" / "installed.json").read_text(encoding="utf-8"))
            assert inst["data_patch_version"] == "0.1.0-d2" and inst["assets_patch_version"] == "0.1.0-a1"

            # Re-launch: should reuse cached verified patches with ZERO re-download
            out2b, dt2b = _run_shipping_until_initialized(
                s2_dir / "JangbaekRPG.exe", s2_dir, f"{base_url}/manifest.json"
            )
            assert "Installed data_patch.pak" not in out2b, f"Scenario 2b unexpectedly re-downloaded data:\n{out2b}"
            assert "Installed assets_patch.pak" not in out2b, f"Scenario 2b unexpectedly re-downloaded assets:\n{out2b}"
            assert "data_patch=ON, assets_patch=ON, client_update=NONE" in out2b, f"Scenario 2b cache mount failed:\n{out2b}"
            print(f"[PatchE2E] Scenario 2 (Hot-Patch Download + Overlay Mount + Cache Hit) PASS ({dt2:.2f}s / cached {dt2b:.2f}s)")

            # ------------------------------------------------------------------
            # Scenario 3: Outdated Client Update Notification (Incompatible Patch Blocked)
            # ------------------------------------------------------------------
            subprocess.run(
                [
                    sys.executable,
                    str(root / "tools" / "pack_release.py"),
                    "--patch-out", str(srv_dir),
                    "--base-url", base_url,
                    "--client-version", "0.2.0",
                    "--min-client-version", "0.2.0",
                    "--latest-client-version", "0.2.0",
                    "--force-client-update",
                    "--download-url", "https://github.com/Leehague/FromAIOnlyclientLLMGameProj/releases/latest",
                    "--notice-title", "새 데모 버전(v0.2.0) 출시 안내",
                    "--notice-message", "신규 시스템이 추가된 새 설치본으로 업데이트해 주세요.",
                    "--data-patch-version", "0.2.0-d1",
                ],
                check=True,
                capture_output=True,
                text=True,
                encoding="utf-8",
            )

            s3_dir = tmp / "client_s3"
            shutil.copytree(dist_dir, s3_dir)
            out3, dt3 = _run_shipping_until_initialized(
                s3_dir / "JangbaekRPG.exe", s3_dir, f"{base_url}/manifest.json"
            )
            assert "[PatchClient] Client reinstall required (0.1.0 -> 0.2.0)" in out3, f"Scenario 3 missing update log:\n{out3}"
            assert "data_patch=OFF, assets_patch=OFF, client_update=REQUIRED" in out3, f"Scenario 3 VFS log mismatch:\n{out3}"
            assert not (s3_dir / "patches" / "data_patch.pak").exists(), "Scenario 3 downloaded incompatible patch!"
            assert "[GameManager] Initialized: UIManager" in out3, f"Scenario 3 did not finish init:\n{out3}"
            print(f"[PatchE2E] Scenario 3 (Client Reinstall Notice & Incompatible Patch Guard) PASS ({dt3:.2f}s)")
        finally:
            httpd.shutdown()
            httpd.server_close()

    print("[PatchE2E] ALL 3 SCENARIOS PASSED!")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
