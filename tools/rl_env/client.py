"""Low-overhead JSONL subprocess bridge to `JangbaekRPG.exe --rl-env`."""

from __future__ import annotations

import json
import subprocess
from pathlib import Path
from typing import Any, Dict, List, Optional


def resolve_default_exe(project_root: Optional[Path] = None) -> Path:
    root = project_root or Path(__file__).resolve().parents[2]
    candidates = [
        root / "build" / "Release" / "JangbaekRPG.exe",
        root / "build" / "RelWithDebInfo" / "JangbaekRPG.exe",
        root / "build" / "Debug" / "JangbaekRPG.exe",
    ]
    for cand in candidates:
        if cand.exists():
            return cand
    return candidates[0]


class JangbaekRLProcess:
    """Manages a persistent headless C++ simulation process over stdin/stdout JSONL."""

    def __init__(
        self,
        exe_path: Optional[str | Path] = None,
        cwd: Optional[str | Path] = None,
    ) -> None:
        self.project_root = Path(cwd) if cwd else Path(__file__).resolve().parents[2]
        self.exe_path = Path(exe_path) if exe_path else resolve_default_exe(self.project_root)
        self._proc: Optional[subprocess.Popen[str]] = None

    def start(self) -> Dict[str, Any]:
        if self._proc is not None and self._proc.poll() is None:
            return self.ping()
        if not self.exe_path.exists():
            raise FileNotFoundError(
                f"Headless RL binary not found: {self.exe_path}. "
                "Build first with: powershell -ExecutionPolicy Bypass -File build.ps1 -SmokeTest"
            )
        self._proc = subprocess.Popen(
            [str(self.exe_path), "--rl-env"],
            cwd=str(self.project_root),
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
            encoding="utf-8",
            bufsize=1,
        )
        return self.ping()

    def _send(self, payload: Dict[str, Any]) -> Dict[str, Any]:
        if self._proc is None or self._proc.poll() is not None:
            raise RuntimeError("Headless RL process is not running. Call start() first.")
        assert self._proc.stdin is not None and self._proc.stdout is not None
        self._proc.stdin.write(json.dumps(payload, separators=(",", ":")) + "\n")
        self._proc.stdin.flush()
        raw = self._proc.stdout.readline()
        if not raw:
            err = ""
            if self._proc.stderr is not None:
                err = self._proc.stderr.read()
            raise RuntimeError(f"Headless RL process terminated unexpectedly.\nstderr:\n{err}")
        resp = json.loads(raw)
        if not resp.get("ok", False):
            raise RuntimeError(f"RL-Env error: {resp.get('error', resp)}")
        return resp

    def ping(self) -> Dict[str, Any]:
        return self._send({"cmd": "ping"})

    def reset(
        self,
        *,
        arena: str = "mindscape",
        seed: int = 42,
        stage: int = 1,
        player_level: int = 5,
        skills: Optional[List[str]] = None,
        ban_player_dosul: bool = False,
        player_mode: str = "heuristic",
        reward_profile: str = "ingame_fun",
        trace: bool = False,
        dt: float = 1.0 / 30.0,
        frame_skip: int = 4,
        max_steps: int = 450,
    ) -> Dict[str, Any]:
        req: Dict[str, Any] = {
            "cmd": "reset",
            "arena": arena,
            "seed": int(seed),
            "stage": int(stage),
            "player_level": int(player_level),
            "ban_player_dosul": bool(ban_player_dosul),
            "player_mode": player_mode,
            "reward_profile": reward_profile,
            "trace": bool(trace),
            "dt": float(dt),
            "frame_skip": int(frame_skip),
            "max_steps": int(max_steps),
        }
        if skills is not None:
            req["skills"] = list(skills)
        return self._send(req)

    def register_skill(self, skill_spec: Dict[str, Any]) -> Dict[str, Any]:
        """Dynamically registers/updates a transient procedural skill spec in C++ DataManager."""
        return self._send({"cmd": "register_skill", "skill": skill_spec})

    def step(self, action: int, player_action: Optional[int] = None) -> Dict[str, Any]:
        req: Dict[str, Any] = {"cmd": "step", "action": int(action)}
        if player_action is not None:
            req["player_action"] = int(player_action)
        return self._send(req)

    def infer(
        self,
        model_path: str,
        obs: List[float],
        action_mask: Optional[List[bool]] = None,
        temperature: float = 0.0,
    ) -> Dict[str, Any]:
        """Executes real compiled C++ `RLPolicyModel` forward pass & masked selection."""
        req: Dict[str, Any] = {
            "cmd": "infer",
            "model_path": str(model_path),
            "obs": [float(x) for x in obs],
            "temperature": float(temperature),
        }
        if action_mask is not None:
            req["action_mask"] = [bool(b) for b in action_mask]
        return self._send(req)

    def close(self) -> None:
        if self._proc is None:
            return
        try:
            if self._proc.poll() is None:
                self._send({"cmd": "close"})
                self._proc.wait(timeout=3.0)
        except Exception:
            try:
                self._proc.kill()
            except Exception:
                pass
        finally:
            self._proc = None

    def __enter__(self) -> "JangbaekRLProcess":
        self.start()
        return self

    def __exit__(self, exc_type, exc_val, exc_tb) -> None:
        self.close()
