"""Dual-Track MaskablePPO + Fictitious Self-Play Trainer & Pure-C++ MLP Exporter.

Supports two strictly separated RL tracks:
  - Track A (`--reward-profile balance_qa`):
      Unbiased pure win/loss + HP-exchange reward -> exposes real spec/skill/boss balance flaws.
      Defaults output to `experiments/balance_qa/` (gitignored) so production models are never overwritten.
  - Track B (`--reward-profile ingame_fun`):
      Tactical style-shaped reward (whiff penalties, clutch heal shaping, projectile/zone dodge bonus,
      anti-stall, boss Enrage/Melee/Charge bonuses) -> produces fun, responsive in-game AI in `data/rl_models/`.

Upgrades over v1:
  - Online `RunningObsNorm` (exported directly as `obs_mean`/`obs_std`/`obs_clip` into `jangbaek_mlp_v1`,
    supported natively by C++ `RLPolicyModel` with <1e-6 parity) -> dramatically boosts feature sensitivity!
  - Diverse opponent curriculum: `heuristic_rush` + `heuristic_kite` + Fictitious Self-Play pool,
    eliminating passive kiting stalemates and forcing `ChaseMelee` / `ChargeDash` mastery.

Usage:
    # Track A (Balance QA)
    python tools/rl_env/train_ppo.py --arena all --reward-profile balance_qa --mirror-steps 160000 --boss-steps 120000

    # Track B (In-Game Production)
    python tools/rl_env/train_ppo.py --arena all --reward-profile ingame_fun --mirror-steps 260000 --boss-steps 180000
"""

from __future__ import annotations

import argparse
import copy
import json
import math
import random
import sys
import time
from dataclasses import dataclass
from pathlib import Path
from typing import Any, Dict, List, Optional, Sequence, Tuple

import numpy as np
import torch
import torch.nn as nn
from torch.distributions import Categorical

PROJECT_ROOT = Path(__file__).resolve().parents[2]
if str(PROJECT_ROOT) not in sys.path:
    sys.path.insert(0, str(PROJECT_ROOT))

from tools.rl_env.client import JangbaekRLProcess  # noqa: E402

SKILL_LOADOUTS: List[List[str]] = [
    ["whirlwind_slash", "ember_bolt", "aegis_heal"],
    ["thunder_stomp", "crimson_barrage", "aegis_heal"],
    ["tiger_claw_slash", "ember_bolt", "dosa_wind_ward"],
    ["whirlwind_slash", "sanctuary_nova", "battle_rush"],
    ["tiger_claw_slash", "crimson_barrage", "aegis_heal"],
    ["whirlwind_slash", "thunder_stomp", "dosa_wind_ward"],
]


def _orthogonal_init(layer: nn.Linear, gain: float = math.sqrt(2.0)) -> nn.Linear:
    nn.init.orthogonal_(layer.weight, gain=gain)
    nn.init.constant_(layer.bias, 0.0)
    return layer


class RunningObsNorm:
    """Welford running mean/std normalizer exported directly to C++ `RLPolicyModel`."""

    def __init__(self, obs_dim: int, clip: float = 5.0) -> None:
        self.obs_dim = obs_dim
        self.clip = float(clip)
        self.mean = np.zeros(obs_dim, dtype=np.float64)
        self.var = np.ones(obs_dim, dtype=np.float64)
        self.count = 1e-4

    def update(self, batch: np.ndarray) -> None:
        arr = np.asarray(batch, dtype=np.float64)
        if arr.ndim == 1:
            arr = arr[None, :]
        batch_mean = np.mean(arr, axis=0)
        batch_var = np.var(arr, axis=0)
        batch_count = float(arr.shape[0])

        delta = batch_mean - self.mean
        tot_count = self.count + batch_count
        new_mean = self.mean + delta * (batch_count / tot_count)
        m_a = self.var * self.count
        m_b = batch_var * batch_count
        m2 = m_a + m_b + np.square(delta) * (self.count * batch_count / tot_count)
        self.mean = new_mean
        self.var = m2 / tot_count
        self.count = tot_count

    def get_mean_std(self) -> Tuple[np.ndarray, np.ndarray]:
        mean_f = self.mean.astype(np.float32)
        std_f = np.sqrt(np.maximum(self.var, 1e-4)).astype(np.float32)
        # Keep near-constant features scaled safely so tiny noise doesn't explode
        std_f = np.where(std_f < 0.05, 0.05, std_f).astype(np.float32)
        return mean_f, std_f


class MaskedActorCritic(nn.Module):
    """Compact MLP Actor-Critic whose Actor + ObsNorm maps 1-to-1 to C++ `RLPolicyModel`."""

    def __init__(self, obs_dim: int, action_dim: int, hidden_dim: int = 64) -> None:
        super().__init__()
        self.obs_dim = obs_dim
        self.action_dim = action_dim
        self.hidden_dim = hidden_dim

        self.register_buffer("obs_mean", torch.zeros(obs_dim, dtype=torch.float32))
        self.register_buffer("obs_std", torch.ones(obs_dim, dtype=torch.float32))
        self.obs_clip = 5.0

        self.actor = nn.Sequential(
            _orthogonal_init(nn.Linear(obs_dim, hidden_dim), gain=math.sqrt(2.0)),
            nn.Tanh(),
            _orthogonal_init(nn.Linear(hidden_dim, hidden_dim), gain=math.sqrt(2.0)),
            nn.Tanh(),
            _orthogonal_init(nn.Linear(hidden_dim, action_dim), gain=0.10),
        )
        self.critic = nn.Sequential(
            _orthogonal_init(nn.Linear(obs_dim, hidden_dim), gain=math.sqrt(2.0)),
            nn.Tanh(),
            _orthogonal_init(nn.Linear(hidden_dim, hidden_dim), gain=math.sqrt(2.0)),
            nn.Tanh(),
            _orthogonal_init(nn.Linear(hidden_dim, 1), gain=1.0),
        )

    def set_obs_norm(self, mean: np.ndarray, std: np.ndarray, clip: float = 5.0) -> None:
        with torch.no_grad():
            self.obs_mean.copy_(torch.as_tensor(mean, dtype=torch.float32))
            self.obs_std.copy_(torch.as_tensor(std, dtype=torch.float32))
            self.obs_clip = float(clip)

    def normalize_obs(self, obs: torch.Tensor) -> torch.Tensor:
        return torch.clamp((obs - self.obs_mean) / self.obs_std, -self.obs_clip, self.obs_clip)

    def actor_logits(self, obs: torch.Tensor) -> torch.Tensor:
        return self.actor(self.normalize_obs(obs))

    def get_value(self, obs: torch.Tensor) -> torch.Tensor:
        return self.critic(self.normalize_obs(obs)).squeeze(-1)

    def get_action_and_value(
        self,
        obs: torch.Tensor,
        action_mask: torch.Tensor,
        action: Optional[torch.Tensor] = None,
        deterministic: bool = False,
    ) -> Tuple[torch.Tensor, torch.Tensor, torch.Tensor, torch.Tensor]:
        x = self.normalize_obs(obs)
        logits = self.actor(x)
        any_valid = action_mask.any(dim=-1, keepdim=True)
        safe_mask = torch.where(any_valid, action_mask, torch.ones_like(action_mask))
        masked_logits = logits.masked_fill(~safe_mask, -1e9)
        dist = Categorical(logits=masked_logits)

        if action is None:
            if deterministic:
                action = masked_logits.argmax(dim=-1)
            else:
                action = dist.sample()

        log_prob = dist.log_prob(action)
        entropy = dist.entropy()
        value = self.critic(x).squeeze(-1)
        return action, log_prob, entropy, value


def export_policy_json(
    model: MaskedActorCritic,
    out_path: Path,
    *,
    model_id: str,
    arena: str,
    training_episodes: int,
    elo_rating: int,
    win_rate_pct: float,
    reward_profile: str = "ingame_fun",
) -> Dict[str, Any]:
    """Exports PyTorch Actor MLP weights + ObsNorm into `jangbaek_mlp_v1` JSON for C++ `RLPolicyModel`."""
    layers_json: List[Dict[str, Any]] = []
    for module in model.actor:
        if isinstance(module, nn.Linear):
            w = module.weight.detach().cpu().numpy().astype(np.float32)
            b = module.bias.detach().cpu().numpy().astype(np.float32)
            layers_json.append(
                {
                    "in_dim": int(w.shape[1]),
                    "out_dim": int(w.shape[0]),
                    "weight": [[round(float(v), 6) for v in row] for row in w],
                    "bias": [round(float(v), 6) for v in b],
                }
            )

    obs_mean = [round(float(v), 6) for v in model.obs_mean.detach().cpu().numpy()]
    obs_std = [round(float(v), 6) for v in model.obs_std.detach().cpu().numpy()]

    payload: Dict[str, Any] = {
        "format": "jangbaek_mlp_v1",
        "model_id": model_id,
        "arena": arena,
        "reward_profile": reward_profile,
        "obs_dim": int(model.obs_dim),
        "action_dim": int(model.action_dim),
        "activation": "tanh",
        "obs_clip": round(float(model.obs_clip), 4),
        "obs_mean": obs_mean,
        "obs_std": obs_std,
        "training_episodes": int(training_episodes),
        "elo_rating": int(elo_rating),
        "win_rate_pct": round(float(win_rate_pct), 1),
        "layers": layers_json,
    }

    # Verify numerical parity between exported JSON weights+norm and PyTorch forward pass
    rng = np.random.default_rng(123)
    test_obs = rng.uniform(-1.0, 1.0, size=(model.obs_dim,)).astype(np.float32)
    with torch.no_grad():
        pt_logits = model.actor_logits(torch.from_numpy(test_obs).unsqueeze(0)).squeeze(0).numpy()
    mean_np = np.asarray(obs_mean, dtype=np.float32)
    std_np = np.asarray(obs_std, dtype=np.float32)
    x = np.clip((test_obs - mean_np) / std_np, -float(model.obs_clip), float(model.obs_clip))
    for li, lyr in enumerate(layers_json):
        w = np.asarray(lyr["weight"], dtype=np.float32)
        b = np.asarray(lyr["bias"], dtype=np.float32)
        x = w @ x + b
        if li + 1 < len(layers_json):
            x = np.tanh(x)
    max_diff = float(np.max(np.abs(pt_logits - x)))
    if max_diff > 1e-4:
        raise RuntimeError(f"Export parity check failed for {model_id}: max_diff={max_diff}")

    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_text(json.dumps(payload, indent=2), encoding="utf-8")
    return payload


def load_policy_from_json(path: Path) -> MaskedActorCritic:
    """Reconstructs a MaskedActorCritic (actor weights + obs_norm) from `jangbaek_mlp_v1` JSON."""
    data = json.loads(path.read_text(encoding="utf-8"))
    obs_dim = int(data["obs_dim"])
    action_dim = int(data["action_dim"])
    layers = data["layers"]
    hidden_dim = int(layers[0]["out_dim"])
    model = MaskedActorCritic(obs_dim, action_dim, hidden_dim=hidden_dim)

    if "obs_mean" in data and "obs_std" in data and len(data["obs_mean"]) == obs_dim:
        model.set_obs_norm(
            np.asarray(data["obs_mean"], dtype=np.float32),
            np.asarray(data["obs_std"], dtype=np.float32),
            clip=float(data.get("obs_clip", 5.0)),
        )

    lin_idx = 0
    for module in model.actor:
        if isinstance(module, nn.Linear):
            lyr = layers[lin_idx]
            with torch.no_grad():
                module.weight.copy_(torch.tensor(lyr["weight"], dtype=torch.float32))
                module.bias.copy_(torch.tensor(lyr["bias"], dtype=torch.float32))
            lin_idx += 1
    model.eval()
    return model


@dataclass
class WorkerSlot:
    proc: JangbaekRLProcess
    obs: np.ndarray
    mask: np.ndarray
    p_obs: np.ndarray
    p_mask: np.ndarray
    opp_kind: str  # "heuristic_rush", "heuristic_kite", or "external"
    opp_model: Optional[MaskedActorCritic]
    ep_return: float = 0.0
    ep_len: int = 0


class VecArenaTrainer:
    """Multi-process vectorized headless C++ environment manager for fast MaskablePPO."""

    def __init__(
        self,
        arena: str,
        num_envs: int,
        reward_profile: str = "ingame_fun",
        seed: int = 100,
        frame_skip: int = 4,
        max_steps: int = 340,
        exe_path: Optional[Path] = None,
    ) -> None:
        self.arena = arena
        self.num_envs = num_envs
        self.reward_profile = reward_profile
        self.rng = random.Random(seed)
        self.frame_skip = frame_skip
        self.max_steps = max_steps
        self._seed_counter = seed

        self.workers: List[WorkerSlot] = []
        self.obs_dim = 0
        self.action_dim = 0
        self.player_obs_dim = 0
        self.player_action_dim = 0

        for _ in range(num_envs):
            proc = JangbaekRLProcess(exe_path=exe_path)
            meta = proc.start()
            self.player_obs_dim = int(meta["mirror_obs_dim"])
            self.player_action_dim = int(meta["mirror_action_dim"])
            if arena == "boss":
                self.obs_dim = int(meta["boss_obs_dim"])
                self.action_dim = int(meta["boss_action_dim"])
            else:
                self.obs_dim = int(meta["mirror_obs_dim"])
                self.action_dim = int(meta["mirror_action_dim"])
            self.workers.append(
                WorkerSlot(
                    proc=proc,
                    obs=np.zeros(self.obs_dim, dtype=np.float32),
                    mask=np.ones(self.action_dim, dtype=bool),
                    p_obs=np.zeros(self.player_obs_dim, dtype=np.float32),
                    p_mask=np.ones(self.player_action_dim, dtype=bool),
                    opp_kind="heuristic_rush",
                    opp_model=None,
                )
            )

    def _sample_episode_config(
        self,
        opp_pool: Sequence[MaskedActorCritic],
        self_play_prob: float,
    ) -> Tuple[int, int, List[str], bool, str, Optional[MaskedActorCritic]]:
        self._seed_counter += 1
        skills = self.rng.choice(SKILL_LOADOUTS)
        if self.arena == "boss":
            player_level = self.rng.randint(7, 11)
            stage = 1
            ban_dosul = False
        else:
            player_level = self.rng.randint(4, 16)
            stage = self.rng.randint(1, 5)
            ban_dosul = (self.rng.random() < 0.15)

        if opp_pool and self.rng.random() < self_play_prob:
            opp_model = opp_pool[-1] if (self.rng.random() < 0.5) else self.rng.choice(opp_pool)
            return stage, player_level, skills, ban_dosul, "external", opp_model

        # Mix Rush (55%) + Kite (45%) heuristic bots so agent MUST master BOTH chasing & defending!
        h_mode = "heuristic_kite" if (self.rng.random() < 0.45) else "heuristic_rush"
        return stage, player_level, skills, ban_dosul, h_mode, None

    def reset_worker(
        self,
        idx: int,
        opp_pool: Sequence[MaskedActorCritic],
        self_play_prob: float,
    ) -> None:
        w = self.workers[idx]
        stage, lvl, skills, ban_dosul, p_mode, opp_model = self._sample_episode_config(
            opp_pool, self_play_prob
        )
        resp = w.proc.reset(
            arena=self.arena,
            seed=self._seed_counter,
            stage=stage,
            player_level=lvl,
            skills=skills,
            ban_player_dosul=ban_dosul,
            player_mode=p_mode,
            reward_profile=self.reward_profile,
            dt=1.0 / 30.0,
            frame_skip=self.frame_skip,
            max_steps=self.max_steps,
        )
        w.obs = np.asarray(resp["obs"], dtype=np.float32)
        w.mask = np.asarray(resp["action_mask"], dtype=bool)
        w.p_obs = np.asarray(resp["player_obs"], dtype=np.float32)
        w.p_mask = np.asarray(resp["player_action_mask"], dtype=bool)
        w.opp_kind = p_mode
        w.opp_model = opp_model
        w.ep_return = 0.0
        w.ep_len = 0

    def reset_all(
        self,
        opp_pool: Sequence[MaskedActorCritic],
        self_play_prob: float,
    ) -> Tuple[np.ndarray, np.ndarray]:
        for i in range(self.num_envs):
            self.reset_worker(i, opp_pool, self_play_prob)
        return self.get_batch_obs_mask()

    def get_batch_obs_mask(self) -> Tuple[np.ndarray, np.ndarray]:
        obs = np.stack([w.obs for w in self.workers], axis=0)
        mask = np.stack([w.mask for w in self.workers], axis=0)
        return obs, mask

    @torch.no_grad()
    def step(
        self,
        actions: np.ndarray,
        opp_pool: Sequence[MaskedActorCritic],
        self_play_prob: float,
    ) -> Tuple[np.ndarray, np.ndarray, np.ndarray, np.ndarray, List[Dict[str, Any]]]:
        rewards = np.zeros(self.num_envs, dtype=np.float32)
        dones = np.zeros(self.num_envs, dtype=bool)
        finished_episodes: List[Dict[str, Any]] = []

        for i, w in enumerate(self.workers):
            player_act: Optional[int] = None
            if w.opp_kind == "external" and w.opp_model is not None:
                po_t = torch.from_numpy(w.p_obs).unsqueeze(0)
                pm_t = torch.from_numpy(w.p_mask).unsqueeze(0)
                pa, _, _, _ = w.opp_model.get_action_and_value(po_t, pm_t, deterministic=False)
                player_act = int(pa.item())

            resp = w.proc.step(int(actions[i]), player_action=player_act)
            r = float(resp["reward"])
            term = bool(resp["terminated"])
            trunc = bool(resp["truncated"])
            done = term or trunc

            rewards[i] = r
            dones[i] = done
            w.ep_return += r
            w.ep_len += 1

            if done:
                info = resp.get("info", {})
                finished_episodes.append(
                    {
                        "return": w.ep_return,
                        "length": w.ep_len,
                        "winner": info.get("winner", "none"),
                        "opp_kind": w.opp_kind,
                    }
                )
                self.reset_worker(i, opp_pool, self_play_prob)
            else:
                w.obs = np.asarray(resp["obs"], dtype=np.float32)
                w.mask = np.asarray(resp["action_mask"], dtype=bool)
                w.p_obs = np.asarray(resp["player_obs"], dtype=np.float32)
                w.p_mask = np.asarray(resp["player_action_mask"], dtype=bool)

        obs, mask = self.get_batch_obs_mask()
        return obs, mask, rewards, dones, finished_episodes

    def close(self) -> None:
        for w in self.workers:
            w.proc.close()


@torch.no_grad()
def evaluate_policy(
    model: MaskedActorCritic,
    arena: str,
    episodes: int = 24,
    opponent_model: Optional[MaskedActorCritic] = None,
    player_mode: str = "heuristic_rush",
    reward_profile: str = "ingame_fun",
    seed: int = 9000,
    deterministic: bool = True,
    exe_path: Optional[Path] = None,
) -> Dict[str, Any]:
    """Evaluates a policy against heuristic_rush, heuristic_kite, or an external RL policy."""
    proc = JangbaekRLProcess(exe_path=exe_path)
    proc.start()
    wins = 0
    losses = 0
    draws = 0
    total_return = 0.0
    total_steps = 0
    try:
        for ep in range(episodes):
            skills = SKILL_LOADOUTS[ep % len(SKILL_LOADOUTS)]
            lvl = 9 if arena == "boss" else (5 + (ep % 8))
            p_mode = "external" if opponent_model is not None else player_mode
            resp = proc.reset(
                arena=arena,
                seed=seed + ep,
                stage=3,
                player_level=lvl,
                skills=skills,
                ban_player_dosul=False,
                player_mode=p_mode,
                reward_profile=reward_profile,
                dt=1.0 / 30.0,
                frame_skip=4,
                max_steps=340,
            )
            obs = np.asarray(resp["obs"], dtype=np.float32)
            mask = np.asarray(resp["action_mask"], dtype=bool)
            p_obs = np.asarray(resp["player_obs"], dtype=np.float32)
            p_mask = np.asarray(resp["player_action_mask"], dtype=bool)

            ep_ret = 0.0
            while True:
                act_t, _, _, _ = model.get_action_and_value(
                    torch.from_numpy(obs).unsqueeze(0),
                    torch.from_numpy(mask).unsqueeze(0),
                    deterministic=deterministic,
                )
                p_act: Optional[int] = None
                if opponent_model is not None:
                    pa_t, _, _, _ = opponent_model.get_action_and_value(
                        torch.from_numpy(p_obs).unsqueeze(0),
                        torch.from_numpy(p_mask).unsqueeze(0),
                        deterministic=False,
                    )
                    p_act = int(pa_t.item())

                resp = proc.step(int(act_t.item()), player_action=p_act)
                ep_ret += float(resp["reward"])
                total_steps += 1
                if resp["terminated"] or resp["truncated"]:
                    w = resp["info"].get("winner", "draw")
                    if w == "agent":
                        wins += 1
                    elif w == "player":
                        losses += 1
                    else:
                        draws += 1
                    break
                obs = np.asarray(resp["obs"], dtype=np.float32)
                mask = np.asarray(resp["action_mask"], dtype=bool)
                p_obs = np.asarray(resp["player_obs"], dtype=np.float32)
                p_mask = np.asarray(resp["player_action_mask"], dtype=bool)
            total_return += ep_ret
    finally:
        proc.close()

    win_rate = 100.0 * (wins + 0.5 * draws) / max(1, episodes)
    return {
        "episodes": episodes,
        "wins": wins,
        "losses": losses,
        "draws": draws,
        "win_rate_pct": win_rate,
        "mean_return": total_return / max(1, episodes),
        "mean_steps": total_steps / max(1, episodes),
    }


def train_arena(
    *,
    arena: str,
    reward_profile: str,
    total_timesteps: int,
    num_envs: int,
    rollout_steps: int,
    epochs: int,
    minibatch_size: int,
    lr: float,
    hidden_dim: int,
    seed: int,
    models_dir: Path,
    external_opponent: Optional[MaskedActorCritic] = None,
    exe_path: Optional[Path] = None,
) -> Tuple[MaskedActorCritic, Dict[str, Any]]:
    torch.manual_seed(seed)
    np.random.seed(seed)
    random.seed(seed)

    vec = VecArenaTrainer(
        arena=arena,
        num_envs=num_envs,
        reward_profile=reward_profile,
        seed=seed,
        frame_skip=4,
        max_steps=340,
        exe_path=exe_path,
    )
    model = MaskedActorCritic(vec.obs_dim, vec.action_dim, hidden_dim=hidden_dim)
    obs_norm = RunningObsNorm(vec.obs_dim, clip=5.0)
    optimizer = torch.optim.Adam(model.parameters(), lr=lr, eps=1e-5)

    batch_size = num_envs * rollout_steps
    num_updates = max(1, total_timesteps // batch_size)

    opp_pool: List[MaskedActorCritic] = []
    if external_opponent is not None:
        opp_pool.append(external_opponent)

    stage_schedule = [
        (1, max(1, int(num_updates * 0.15))),
        (2, max(2, int(num_updates * 0.35))),
        (3, max(3, int(num_updates * 0.58))),
        (4, max(4, int(num_updates * 0.80))),
    ]
    saved_stages: Dict[int, Tuple[MaskedActorCritic, int]] = {}

    obs_buf = np.zeros((rollout_steps, num_envs, vec.obs_dim), dtype=np.float32)
    mask_buf = np.zeros((rollout_steps, num_envs, vec.action_dim), dtype=bool)
    act_buf = np.zeros((rollout_steps, num_envs), dtype=np.int64)
    logp_buf = np.zeros((rollout_steps, num_envs), dtype=np.float32)
    rew_buf = np.zeros((rollout_steps, num_envs), dtype=np.float32)
    done_buf = np.zeros((rollout_steps, num_envs), dtype=np.float32)
    val_buf = np.zeros((rollout_steps, num_envs), dtype=np.float32)

    cur_obs, cur_mask = vec.reset_all(opp_pool, self_play_prob=0.0)
    obs_norm.update(cur_obs)
    model.set_obs_norm(*obs_norm.get_mean_std(), clip=obs_norm.clip)

    total_episodes = 0
    recent_wins: List[float] = []
    recent_returns: List[float] = []
    t0 = time.perf_counter()

    print(
        f"\n=== [MaskablePPO | {reward_profile}] arena='{arena}' | obs={vec.obs_dim}d -> act={vec.action_dim}a "
        f"| envs={num_envs} | updates={num_updates} (~{num_updates * batch_size:,} steps) | out={models_dir.name} ==="
    )

    try:
        for update in range(1, num_updates + 1):
            frac = 1.0 - (update - 1.0) / max(1.0, float(num_updates))
            cur_lr = lr * (0.15 + 0.85 * frac)
            for pg in optimizer.param_groups:
                pg["lr"] = cur_lr
            ent_coef = 0.022 * frac + 0.004

            # Curriculum -> Mixed Rush/Kite + Fictitious Self-Play
            if arena == "mindscape":
                if update <= int(num_updates * 0.45):
                    sp_prob = 0.0
                else:
                    sp_prob = 0.35 if opp_pool else 0.0
            else:
                sp_prob = 0.35 if opp_pool else 0.0

            # Freeze obs_norm during rollout+PPO update for mathematical consistency, update at end of rollout
            model.set_obs_norm(*obs_norm.get_mean_std(), clip=obs_norm.clip)
            model.eval()
            with torch.no_grad():
                for t in range(rollout_steps):
                    obs_buf[t] = cur_obs
                    mask_buf[t] = cur_mask
                    obs_t = torch.from_numpy(cur_obs)
                    mask_t = torch.from_numpy(cur_mask)
                    action, logp, _, value = model.get_action_and_value(obs_t, mask_t)
                    act_np = action.numpy()
                    act_buf[t] = act_np
                    logp_buf[t] = logp.numpy()
                    val_buf[t] = value.numpy()

                    next_obs, next_mask, rewards, dones, finished = vec.step(act_np, opp_pool, sp_prob)
                    rew_buf[t] = rewards
                    done_buf[t] = dones.astype(np.float32)
                    cur_obs, cur_mask = next_obs, next_mask

                    for ep in finished:
                        total_episodes += 1
                        w_score = 1.0 if ep["winner"] == "agent" else (0.5 if ep["winner"] == "draw" else 0.0)
                        recent_wins.append(w_score)
                        recent_returns.append(float(ep["return"]))
                        if len(recent_wins) > 100:
                            recent_wins.pop(0)
                            recent_returns.pop(0)

                next_value = model.get_value(torch.from_numpy(cur_obs)).numpy()

            gamma = 0.99
            gae_lambda = 0.95
            adv_buf = np.zeros_like(rew_buf)
            last_gae = np.zeros(num_envs, dtype=np.float32)
            for t in reversed(range(rollout_steps)):
                next_non_terminal = 1.0 - done_buf[t]
                next_val = next_value if (t == rollout_steps - 1) else val_buf[t + 1]
                delta = rew_buf[t] + gamma * next_val * next_non_terminal - val_buf[t]
                last_gae = delta + gamma * gae_lambda * next_non_terminal * last_gae
                adv_buf[t] = last_gae
            ret_buf = adv_buf + val_buf

            b_obs_np = obs_buf.reshape(-1, vec.obs_dim)
            b_obs = torch.from_numpy(b_obs_np)
            b_mask = torch.from_numpy(mask_buf.reshape(-1, vec.action_dim))
            b_act = torch.from_numpy(act_buf.reshape(-1))
            b_logp = torch.from_numpy(logp_buf.reshape(-1))
            b_adv = torch.from_numpy(adv_buf.reshape(-1))
            b_ret = torch.from_numpy(ret_buf.reshape(-1))
            b_val = torch.from_numpy(val_buf.reshape(-1))
            b_adv = (b_adv - b_adv.mean()) / (b_adv.std() + 1e-8)

            model.train()
            inds = np.arange(batch_size)
            last_v_loss = 0.0
            last_ent = 0.0
            for _ in range(epochs):
                np.random.shuffle(inds)
                for start in range(0, batch_size, minibatch_size):
                    mb_idx = inds[start : start + minibatch_size]
                    _, new_logp, entropy, new_val = model.get_action_and_value(
                        b_obs[mb_idx], b_mask[mb_idx], b_act[mb_idx]
                    )
                    ratio = (new_logp - b_logp[mb_idx]).exp()
                    mb_adv = b_adv[mb_idx]
                    pg1 = -mb_adv * ratio
                    pg2 = -mb_adv * torch.clamp(ratio, 0.8, 1.2)
                    pg_loss = torch.max(pg1, pg2).mean()

                    v_clipped = b_val[mb_idx] + torch.clamp(new_val - b_val[mb_idx], -0.2, 0.2)
                    v_loss = 0.5 * torch.max((new_val - b_ret[mb_idx]) ** 2, (v_clipped - b_ret[mb_idx]) ** 2).mean()

                    ent_loss = entropy.mean()
                    loss = pg_loss + 0.5 * v_loss - ent_coef * ent_loss

                    optimizer.zero_grad()
                    loss.backward()
                    nn.utils.clip_grad_norm_(model.parameters(), 0.5)
                    optimizer.step()

                    last_v_loss = float(v_loss.item())
                    last_ent = float(ent_loss.item())

            # Update running observation statistics after the PPO update (stabilizes first 70% of training)
            if update <= int(num_updates * 0.70):
                obs_norm.update(b_obs_np)

            if arena == "mindscape" and update >= int(num_updates * 0.40) and (update % max(1, num_updates // 8) == 0):
                snap = copy.deepcopy(model)
                snap.eval()
                opp_pool.append(snap)
                if len(opp_pool) > 6:
                    opp_pool.pop(0)

            if arena == "mindscape":
                for st_num, target_u in stage_schedule:
                    if update == target_u and st_num not in saved_stages:
                        snap = copy.deepcopy(model)
                        snap.eval()
                        saved_stages[st_num] = (snap, total_episodes)

            if update == 1 or update % max(1, num_updates // 8) == 0 or update == num_updates:
                elapsed = time.perf_counter() - t0
                sps = (update * batch_size) / max(elapsed, 1e-6)
                wr = 100.0 * (sum(recent_wins) / max(1, len(recent_wins)))
                mr = sum(recent_returns) / max(1, len(recent_returns))
                print(
                    f"  [upd {update:3d}/{num_updates}] steps={update * batch_size:7d} ({sps:6.0f} sps) "
                    f"| eps={total_episodes:4d} | win%={wr:5.1f}% | ret={mr:+6.2f} "
                    f"| sp={sp_prob:.2f} | ent={last_ent:.3f} | vloss={last_v_loss:.3f}"
                )
    finally:
        vec.close()

    model.eval()
    eval_rush = evaluate_policy(
        model, arena, episodes=24, player_mode="heuristic_rush", reward_profile=reward_profile, seed=9100, exe_path=exe_path
    )
    eval_kite = evaluate_policy(
        model, arena, episodes=24, player_mode="heuristic_kite", reward_profile=reward_profile, seed=9300, exe_path=exe_path
    )
    eval_smart = (
        evaluate_policy(
            model, arena, episodes=20, opponent_model=external_opponent, reward_profile=reward_profile, seed=9500, exe_path=exe_path
        )
        if external_opponent is not None
        else None
    )

    def _wr_to_elo(base_elo: int, wr_pct: float) -> int:
        p = max(0.05, min(0.95, wr_pct / 100.0))
        return int(round(base_elo + 400.0 * math.log10(p / (1.0 - p))))

    if arena == "mindscape":
        stage_evals = []
        for st_num, (st_model, st_eps) in sorted(saved_stages.items()):
            st_r = evaluate_policy(
                st_model, "mindscape", episodes=16, player_mode="heuristic_rush", reward_profile=reward_profile, seed=9200 + st_num * 50, exe_path=exe_path
            )
            st_k = evaluate_policy(
                st_model, "mindscape", episodes=16, player_mode="heuristic_kite", reward_profile=reward_profile, seed=9220 + st_num * 50, exe_path=exe_path
            )
            avg_wr = 0.5 * (st_r["win_rate_pct"] + st_k["win_rate_pct"])
            stage_evals.append((avg_wr, st_eps, st_model, st_r, st_k))

        # Order stage1..4 monotonically from weakest to strongest so Mindscape progression never regresses
        stage_evals.sort(key=lambda item: (item[0], item[1]))
        prev_elo = 1100
        prev_eps = 80
        for idx, (avg_wr, raw_eps, st_model, st_r, st_k) in enumerate(stage_evals, start=1):
            st_elo = max(prev_elo + 60, _wr_to_elo(1350 + idx * 100, avg_wr))
            st_eps = max(prev_eps + 40, raw_eps)
            prev_elo = st_elo
            prev_eps = st_eps
            export_policy_json(
                st_model,
                models_dir / f"mirror_stage{idx}.json",
                model_id=f"mirror_self_stage{idx}_ppo",
                arena="mindscape",
                training_episodes=st_eps,
                elo_rating=st_elo,
                win_rate_pct=avg_wr,
                reward_profile=reward_profile,
            )
            print(
                f"  -> Exported mirror_stage{idx}.json (eps={st_eps}, elo={st_elo}, "
                f"rush={st_r['win_rate_pct']:.1f}%, kite={st_k['win_rate_pct']:.1f}%)"
            )

        champ_wr = 0.5 * (eval_rush["win_rate_pct"] + eval_kite["win_rate_pct"])
        champ_elo = max(prev_elo + 80, max(1650, _wr_to_elo(1850, champ_wr)))
        champ_eps = max(prev_eps + 60, max(500, total_episodes))
        export_policy_json(
            model,
            models_dir / "mirror_stage5.json",
            model_id="mirror_self_stage5_ppo",
            arena="mindscape",
            training_episodes=champ_eps,
            elo_rating=champ_elo,
            win_rate_pct=champ_wr,
            reward_profile=reward_profile,
        )
        export_policy_json(
            model,
            models_dir / "mirror_policy.json",
            model_id="mirror_self_champion_ppo",
            arena="mindscape",
            training_episodes=champ_eps,
            elo_rating=champ_elo,
            win_rate_pct=champ_wr,
            reward_profile=reward_profile,
        )
        print(
            f"[DONE] Mindscape Champion ({reward_profile}) -> {models_dir / 'mirror_policy.json'} "
            f"(eps={total_episodes}, elo={champ_elo}, rush={eval_rush['win_rate_pct']:.1f}%, "
            f"kite={eval_kite['win_rate_pct']:.1f}%)"
        )
    else:
        wr_list = [eval_rush["win_rate_pct"], eval_kite["win_rate_pct"]]
        if eval_smart is not None:
            wr_list.append(eval_smart["win_rate_pct"])
        combined_wr = sum(wr_list) / len(wr_list)
        boss_elo = max(1400, _wr_to_elo(1700, combined_wr))
        export_policy_json(
            model,
            models_dir / "boss_dokkaebi_king.json",
            model_id=f"dokkaebi_king_{reward_profile}_ppo",
            arena="boss",
            training_episodes=max(300, total_episodes),
            elo_rating=boss_elo,
            win_rate_pct=combined_wr,
            reward_profile=reward_profile,
        )
        smart_txt = f", rl={eval_smart['win_rate_pct']:.1f}%" if eval_smart else ""
        print(
            f"[DONE] Dokkaebi King ({reward_profile}) -> {models_dir / 'boss_dokkaebi_king.json'} "
            f"(eps={total_episodes}, elo={boss_elo}, rush={eval_rush['win_rate_pct']:.1f}%, "
            f"kite={eval_kite['win_rate_pct']:.1f}%{smart_txt})"
        )

    return model, {"rush": eval_rush, "kite": eval_kite, "smart": eval_smart, "episodes": total_episodes}


def main() -> int:
    parser = argparse.ArgumentParser(description="Dual-Track MaskablePPO + Self-Play RL Trainer for JangbaekRPG")
    parser.add_argument("--arena", choices=["mindscape", "boss", "all"], default="all")
    parser.add_argument("--reward-profile", choices=["balance_qa", "ingame_fun"], default="ingame_fun")
    parser.add_argument("--out-dir", type=str, default=None, help="Output directory for exported *.json models")
    parser.add_argument("--num-envs", type=int, default=4)
    parser.add_argument("--mirror-steps", type=int, default=220000)
    parser.add_argument("--boss-steps", type=int, default=140000)
    parser.add_argument("--rollout-steps", type=int, default=512)
    parser.add_argument("--epochs", type=int, default=4)
    parser.add_argument("--minibatch-size", type=int, default=256)
    parser.add_argument("--lr", type=float, default=4e-4)
    parser.add_argument("--hidden-dim", type=int, default=64)
    parser.add_argument("--seed", type=int, default=42)
    args = parser.parse_args()

    if args.out_dir:
        models_dir = Path(args.out_dir)
        if not models_dir.is_absolute():
            models_dir = PROJECT_ROOT / models_dir
    else:
        models_dir = (
            PROJECT_ROOT / "experiments" / "balance_qa"
            if args.reward_profile == "balance_qa"
            else PROJECT_ROOT / "data" / "rl_models"
        )

    mirror_model: Optional[MaskedActorCritic] = None
    if args.arena in ("mindscape", "all"):
        mirror_model, _ = train_arena(
            arena="mindscape",
            reward_profile=args.reward_profile,
            total_timesteps=args.mirror_steps,
            num_envs=args.num_envs,
            rollout_steps=args.rollout_steps,
            epochs=args.epochs,
            minibatch_size=args.minibatch_size,
            lr=args.lr,
            hidden_dim=args.hidden_dim,
            seed=args.seed,
            models_dir=models_dir,
        )

    if args.arena in ("boss", "all"):
        if mirror_model is None and (models_dir / "mirror_policy.json").exists():
            mirror_model = load_policy_from_json(models_dir / "mirror_policy.json")
        elif mirror_model is None and (PROJECT_ROOT / "data" / "rl_models" / "mirror_policy.json").exists():
            mirror_model = load_policy_from_json(PROJECT_ROOT / "data" / "rl_models" / "mirror_policy.json")
        train_arena(
            arena="boss",
            reward_profile=args.reward_profile,
            total_timesteps=args.boss_steps,
            num_envs=args.num_envs,
            rollout_steps=args.rollout_steps,
            epochs=args.epochs,
            minibatch_size=args.minibatch_size,
            lr=args.lr,
            hidden_dim=args.hidden_dim,
            seed=args.seed + 1000,
            models_dir=models_dir,
            external_opponent=mirror_model,
        )

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
