"""Gymnasium-compatible (and standalone) RL Environment wrapper for Jangbaek arenas.

Supports:
  - arena="mindscape": 1v1 Mirror-Self breakthrough arena (30-dim obs, 8 discrete actions)
  - arena="boss":      Dokkaebi King Soeppul (dokkaebi_king) boss arena (24-dim obs, 8 discrete actions)
  - Self-Play via `set_opponent_policy(fn(player_obs, player_action_mask) -> int)`
  - MaskablePPO (`sb3-contrib`) compatible `action_masks()` method
"""

from __future__ import annotations

from pathlib import Path
from typing import Any, Callable, Dict, List, Optional, Tuple

from .client import JangbaekRLProcess

try:
    import numpy as np  # type: ignore
except ImportError:  # pragma: no cover
    np = None  # type: ignore

try:
    import gymnasium as gym  # type: ignore
    from gymnasium import spaces  # type: ignore

    _BaseEnv = gym.Env
except ImportError:  # pragma: no cover
    gym = None  # type: ignore
    spaces = None  # type: ignore
    _BaseEnv = object  # type: ignore

OpponentPolicyFn = Callable[[Any, List[bool]], int]


class JangbaekArenaEnv(_BaseEnv):
    """Single-process headless C++ combat environment ready for PPO / MaskablePPO / Self-Play."""

    metadata = {"render_modes": []}

    def __init__(
        self,
        arena: str = "mindscape",
        stage: int = 1,
        player_level: int = 5,
        skills: Optional[List[str]] = None,
        ban_player_dosul: bool = False,
        dt: float = 1.0 / 30.0,
        frame_skip: int = 4,
        max_steps: int = 450,
        exe_path: Optional[str | Path] = None,
        opponent_policy: Optional[OpponentPolicyFn] = None,
    ) -> None:
        super().__init__()
        self.arena = arena
        self.stage = stage
        self.player_level = player_level
        self.skills = skills or ["whirlwind_slash", "ember_bolt", "aegis_heal"]
        self.ban_player_dosul = ban_player_dosul
        self.dt = dt
        self.frame_skip = frame_skip
        self.max_steps = max_steps
        self._opponent_policy = opponent_policy

        self._proc = JangbaekRLProcess(exe_path=exe_path)
        meta = self._proc.start()

        if arena == "boss":
            self.obs_dim = int(meta["boss_obs_dim"])
            self.action_dim = int(meta["boss_action_dim"])
        else:
            self.obs_dim = int(meta["mirror_obs_dim"])
            self.action_dim = int(meta["mirror_action_dim"])

        if spaces is not None and np is not None:
            self.observation_space = spaces.Box(
                low=-1.0, high=1.0, shape=(self.obs_dim,), dtype=np.float32
            )
            self.action_space = spaces.Discrete(self.action_dim)

        self._last_action_mask: List[bool] = [True] * self.action_dim
        self._last_player_obs: List[float] = [0.0] * int(meta["mirror_obs_dim"])
        self._last_player_mask: List[bool] = [True] * int(meta["mirror_action_dim"])
        self._episode_seed: int = 42

    def set_opponent_policy(self, policy_fn: Optional[OpponentPolicyFn]) -> None:
        """Attach an external Python policy for the player side (Self-Play), or None for built-in heuristic."""
        self._opponent_policy = policy_fn

    def _format_obs(self, obs_list: List[float]) -> Any:
        if np is not None:
            return np.asarray(obs_list, dtype=np.float32)
        return list(obs_list)

    def action_masks(self) -> Any:
        """Returns boolean valid-action mask (required by sb3-contrib MaskablePPO)."""
        if np is not None:
            return np.asarray(self._last_action_mask, dtype=bool)
        return list(self._last_action_mask)

    def reset(
        self,
        *,
        seed: Optional[int] = None,
        options: Optional[Dict[str, Any]] = None,
    ) -> Tuple[Any, Dict[str, Any]]:
        if seed is not None:
            self._episode_seed = int(seed)
        else:
            self._episode_seed += 1

        opts = options or {}
        player_mode = "external" if self._opponent_policy is not None else "heuristic"
        resp = self._proc.reset(
            arena=opts.get("arena", self.arena),
            seed=self._episode_seed,
            stage=opts.get("stage", self.stage),
            player_level=opts.get("player_level", self.player_level),
            skills=opts.get("skills", self.skills),
            ban_player_dosul=opts.get("ban_player_dosul", self.ban_player_dosul),
            player_mode=player_mode,
            dt=opts.get("dt", self.dt),
            frame_skip=opts.get("frame_skip", self.frame_skip),
            max_steps=opts.get("max_steps", self.max_steps),
        )
        self._last_action_mask = list(resp["action_mask"])
        self._last_player_obs = list(resp["player_obs"])
        self._last_player_mask = list(resp["player_action_mask"])
        info = dict(resp.get("info", {}))
        info["action_mask"] = list(self._last_action_mask)
        info["player_obs"] = list(self._last_player_obs)
        info["player_action_mask"] = list(self._last_player_mask)
        return self._format_obs(resp["obs"]), info

    def step(self, action: int) -> Tuple[Any, float, bool, bool, Dict[str, Any]]:
        player_action: Optional[int] = None
        if self._opponent_policy is not None:
            p_obs = self._format_obs(self._last_player_obs)
            player_action = int(self._opponent_policy(p_obs, list(self._last_player_mask)))

        resp = self._proc.step(int(action), player_action=player_action)
        self._last_action_mask = list(resp["action_mask"])
        self._last_player_obs = list(resp["player_obs"])
        self._last_player_mask = list(resp["player_action_mask"])

        info = dict(resp.get("info", {}))
        info["action_mask"] = list(self._last_action_mask)
        info["player_obs"] = list(self._last_player_obs)
        info["player_action_mask"] = list(self._last_player_mask)
        return (
            self._format_obs(resp["obs"]),
            float(resp["reward"]),
            bool(resp["terminated"]),
            bool(resp["truncated"]),
            info,
        )

    def close(self) -> None:
        self._proc.close()

    def __enter__(self) -> "JangbaekArenaEnv":
        return self

    def __exit__(self, exc_type, exc_val, exc_tb) -> None:
        self.close()
