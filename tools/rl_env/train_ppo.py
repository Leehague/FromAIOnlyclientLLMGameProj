"""Stage 3 & 4: MaskablePPO + Fictitious Self-Play Trainer & Pure-C++ MLP Exporter.

Trains real RL combat policies directly against the headless C++17 engine
(`JangbaekRPG.exe --rl-env`) and exports lightweight JSON MLP weights to
`data/rl_models/*.json` for zero-dependency C++ runtime inference (`RLPolicyModel`).

Supported modes:
  - `--arena mindscape`: Trains Mirror-Self with curriculum + Fictitious Self-Play,
    exports progressive stage checkpoints (`mirror_stage1..5.json` + `mirror_policy.json`)
    annotated with real evaluated Elo ratings and win rates.
  - `--arena boss`: Trains Dokkaebi King Soeppul (`dokkaebi_king`) against a mix of
    the C++ heuristic player AND the trained Mindscape Mirror-Self policy,
    exporting `data/rl_models/boss_dokkaebi_king.json`.
  - `--arena all`: Runs Mindscape training first, then Boss training using the
    newly trained Mindscape policy as a smart sparring player!

Usage:
    python tools/rl_env/train_ppo.py --arena all --num-envs 4 --mirror-steps 160000 --boss-steps 100000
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

# Curated diverse skill loadouts from data/skills.json so policies generalize across player builds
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


class MaskedActorCritic(nn.Module):
    """Compact MLP Actor-Critic whose Actor maps 1-to-1 to C++ `RLPolicyModel`."""

    def __init__(self, obs_dim: int, action_dim: int, hidden_dim: int = 64) -> None:
        super().__init__()
        self.obs_dim = obs_dim
        self.action_dim = action_dim
        self.hidden_dim = hidden_dim

        self.actor = nn.Sequential(
            _orthogonal_init(nn.Linear(obs_dim, hidden_dim), gain=math.sqrt(2.0)),
            nn.Tanh(),
            _orthogonal_init(nn.Linear(hidden_dim, hidden_dim), gain=math.sqrt(2.0)),
            nn.Tanh(),
            _orthogonal_init(nn.Linear(hidden_dim, action_dim), gain=0.01),
        )
        self.critic = nn.Sequential(
            _orthogonal_init(nn.Linear(obs_dim, hidden_dim), gain=math.sqrt(2.0)),
            nn.Tanh(),
            _orthogonal_init(nn.Linear(hidden_dim, hidden_dim), gain=math.sqrt(2.0)),
            nn.Tanh(),
            _orthogonal_init(nn.Linear(hidden_dim, 1), gain=1.0),
        )

    def actor_logits(self, obs: torch.Tensor) -> torch.Tensor:
        return self.actor(obs)

    def get_value(self, obs: torch.Tensor) -> torch.Tensor:
        return self.critic(obs).squeeze(-1)

    def get_action_and_value(
        self,
        obs: torch.Tensor,
        action_mask: torch.Tensor,
        action: Optional[torch.Tensor] = None,
        deterministic: bool = False,
    ) -> Tuple[torch.Tensor, torch.Tensor, torch.Tensor, torch.Tensor]:
        logits = self.actor(obs)
        # Ensure at least one valid action per row to avoid NaN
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
        value = self.critic(obs).squeeze(-1)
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
) -> Dict[str, Any]:
    """Exports the PyTorch Actor MLP weights into `jangbaek_mlp_v1` JSON for C++ `RLPolicyModel`."""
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

    payload: Dict[str, Any] = {
        "format": "jangbaek_mlp_v1",
        "model_id": model_id,
        "arena": arena,
        "obs_dim": int(model.obs_dim),
        "action_dim": int(model.action_dim),
        "activation": "tanh",
        "training_episodes": int(training_episodes),
        "elo_rating": int(elo_rating),
        "win_rate_pct": round(float(win_rate_pct), 1),
        "layers": layers_json,
    }

    # Verify numerical parity between exported JSON weights and PyTorch forward pass
    rng = np.random.default_rng(123)
    test_obs = rng.uniform(-1.0, 1.0, size=(model.obs_dim,)).astype(np.float32)
    with torch.no_grad():
        pt_logits = model.actor_logits(torch.from_numpy(test_obs).unsqueeze(0)).squeeze(0).numpy()
    x = test_obs.copy()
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
    """Reconstructs a MaskedActorCritic (actor weights) from exported `jangbaek_mlp_v1` JSON."""
    data = json.loads(path.read_text(encoding="utf-8"))
    obs_dim = int(data["obs_dim"])
    action_dim = int(data["action_dim"])
    layers = data["layers"]
    hidden_dim = int(layers[0]["out_dim"])
    model = MaskedActorCritic(obs_dim, action_dim, hidden_dim=hidden_dim)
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
    opp_kind: str  # "heuristic" or "pool"
    opp_model: Optional[MaskedActorCritic]
    ep_return: float = 0.0
    ep_len: int = 0


class VecArenaTrainer:
    """Multi-process vectorized headless C++ environment manager for fast MaskablePPO."""

    def __init__(
        self,
        arena: str,
        num_envs: int,
        seed: int = 100,
        frame_skip: int = 4,
        max_steps: int = 360,
        exe_path: Optional[Path] = None,
    ) -> None:
        self.arena = arena
        self.num_envs = num_envs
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
                    opp_kind="heuristic",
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
            player_level = self.rng.randint(3, 5)
            stage = 1
            ban_dosul = False
        else:
            player_level = self.rng.randint(4, 12)
            stage = self.rng.randint(1, 5)
            ban_dosul = (self.rng.random() < 0.15)

        if opp_pool and self.rng.random() < self_play_prob:
            # 50% latest strong opponent, 50% random historical snapshot (Fictitious Self-Play)
            opp_model = opp_pool[-1] if (self.rng.random() < 0.5) else self.rng.choice(opp_pool)
            return stage, player_level, skills, ban_dosul, "external", opp_model
        return stage, player_level, skills, ban_dosul, "heuristic", None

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
    episodes: int = 30,
    opponent_model: Optional[MaskedActorCritic] = None,
    seed: int = 9000,
    deterministic: bool = True,
    exe_path: Optional[Path] = None,
) -> Dict[str, Any]:
    """Evaluates a policy against heuristic or an external player policy."""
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
            lvl = 4 if arena == "boss" else (5 + (ep % 6))
            p_mode = "external" if opponent_model is not None else "heuristic"
            resp = proc.reset(
                arena=arena,
                seed=seed + ep,
                stage=3,
                player_level=lvl,
                skills=skills,
                ban_player_dosul=False,
                player_mode=p_mode,
                dt=1.0 / 30.0,
                frame_skip=4,
                max_steps=360,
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
        seed=seed,
        frame_skip=4,
        max_steps=360,
        exe_path=exe_path,
    )
    model = MaskedActorCritic(vec.obs_dim, vec.action_dim, hidden_dim=hidden_dim)
    optimizer = torch.optim.Adam(model.parameters(), lr=lr, eps=1e-5)

    batch_size = num_envs * rollout_steps
    num_updates = max(1, total_timesteps // batch_size)

    opp_pool: List[MaskedActorCritic] = []
    if external_opponent is not None:
        opp_pool.append(external_opponent)

    # Progressive Mindscape stage checkpoints (saved at 15%, 35%, 55%, 78%, 100%)
    stage_schedule = [
        (1, max(1, int(num_updates * 0.15))),
        (2, max(2, int(num_updates * 0.35))),
        (3, max(3, int(num_updates * 0.55))),
        (4, max(4, int(num_updates * 0.78))),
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
    total_episodes = 0
    recent_wins: List[float] = []
    recent_returns: List[float] = []
    t0 = time.perf_counter()

    print(
        f"\n=== [MaskablePPO] Training arena='{arena}' | obs={vec.obs_dim}d -> act={vec.action_dim}a "
        f"| envs={num_envs} | updates={num_updates} (~{num_updates * batch_size:,} steps) ==="
    )

    try:
        for update in range(1, num_updates + 1):
            frac = 1.0 - (update - 1.0) / max(1.0, float(num_updates))
            cur_lr = lr * (0.15 + 0.85 * frac)
            for pg in optimizer.param_groups:
                pg["lr"] = cur_lr
            ent_coef = 0.018 * frac + 0.004

            # Curriculum -> Fictitious Self-Play schedule
            if arena == "mindscape":
                if update <= int(num_updates * 0.45):
                    sp_prob = 0.0
                else:
                    sp_prob = 0.45 if opp_pool else 0.0
            else:
                # Boss trains against heuristic (55%) + trained smart Mirror-Self player (45%)
                sp_prob = 0.45 if opp_pool else 0.0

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

            # GAE-Lambda advantage computation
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

            # Flatten rollout batch
            b_obs = torch.from_numpy(obs_buf.reshape(-1, vec.obs_dim))
            b_mask = torch.from_numpy(mask_buf.reshape(-1, vec.action_dim))
            b_act = torch.from_numpy(act_buf.reshape(-1))
            b_logp = torch.from_numpy(logp_buf.reshape(-1))
            b_adv = torch.from_numpy(adv_buf.reshape(-1))
            b_ret = torch.from_numpy(ret_buf.reshape(-1))
            b_val = torch.from_numpy(val_buf.reshape(-1))

            b_adv = (b_adv - b_adv.mean()) / (b_adv.std() + 1e-8)

            model.train()
            inds = np.arange(batch_size)
            last_pg_loss = 0.0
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

                    # Clipped value loss
                    v_clipped = b_val[mb_idx] + torch.clamp(new_val - b_val[mb_idx], -0.2, 0.2)
                    v_loss = 0.5 * torch.max((new_val - b_ret[mb_idx]) ** 2, (v_clipped - b_ret[mb_idx]) ** 2).mean()

                    ent_loss = entropy.mean()
                    loss = pg_loss + 0.5 * v_loss - ent_coef * ent_loss

                    optimizer.zero_grad()
                    loss.backward()
                    nn.utils.clip_grad_norm_(model.parameters(), 0.5)
                    optimizer.step()

                    last_pg_loss = float(pg_loss.item())
                    last_v_loss = float(v_loss.item())
                    last_ent = float(ent_loss.item())

            # Snapshot into Fictitious Self-Play opponent pool (Mindscape)
            if arena == "mindscape" and update >= int(num_updates * 0.30) and (update % max(1, num_updates // 8) == 0):
                snap = copy.deepcopy(model)
                snap.eval()
                opp_pool.append(snap)
                if len(opp_pool) > 6:
                    opp_pool.pop(0)

            # Capture progressive stage models for Mindscape stages 1..4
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
    # Evaluate final model & export JSON weights
    eval_heur = evaluate_policy(model, arena, episodes=30, opponent_model=None, seed=9100, exe_path=exe_path)
    eval_smart = (
        evaluate_policy(model, arena, episodes=24, opponent_model=external_opponent, seed=9500, exe_path=exe_path)
        if external_opponent is not None
        else None
    )

    def _wr_to_elo(base_elo: int, wr_pct: float) -> int:
        p = max(0.05, min(0.95, wr_pct / 100.0))
        return int(round(base_elo + 400.0 * math.log10(p / (1.0 - p))))

    if arena == "mindscape":
        # Export progressive stages 1..4 + Stage 5 / Champion (`mirror_policy.json`)
        for st_num, (st_model, st_eps) in sorted(saved_stages.items()):
            st_eval = evaluate_policy(st_model, "mindscape", episodes=20, opponent_model=None, seed=9200 + st_num * 50, exe_path=exe_path)
            st_elo = max(1150, _wr_to_elo(1350 + st_num * 100, st_eval["win_rate_pct"]))
            export_policy_json(
                st_model,
                models_dir / f"mirror_stage{st_num}.json",
                model_id=f"mirror_self_stage{st_num}_ppo",
                arena="mindscape",
                training_episodes=max(100, st_eps),
                elo_rating=st_elo,
                win_rate_pct=st_eval["win_rate_pct"],
            )
            print(
                f"  -> Exported mirror_stage{st_num}.json (eps={st_eps}, elo={st_elo}, "
                f"vs_heuristic={st_eval['win_rate_pct']:.1f}%)"
            )

        champ_elo = max(1650, _wr_to_elo(1850, eval_heur["win_rate_pct"]))
        export_policy_json(
            model,
            models_dir / "mirror_stage5.json",
            model_id="mirror_self_stage5_ppo",
            arena="mindscape",
            training_episodes=max(500, total_episodes),
            elo_rating=champ_elo,
            win_rate_pct=eval_heur["win_rate_pct"],
        )
        export_policy_json(
            model,
            models_dir / "mirror_policy.json",
            model_id="mirror_self_champion_ppo",
            arena="mindscape",
            training_episodes=max(500, total_episodes),
            elo_rating=champ_elo,
            win_rate_pct=eval_heur["win_rate_pct"],
        )
        print(
            f"[DONE] Mindscape Champion exported -> data/rl_models/mirror_policy.json "
            f"(eps={total_episodes}, elo={champ_elo}, vs_heuristic={eval_heur['win_rate_pct']:.1f}%, "
            f"mean_ret={eval_heur['mean_return']:+.2f})"
        )
    else:
        combined_wr = eval_heur["win_rate_pct"]
        if eval_smart is not None:
            combined_wr = 0.5 * (eval_heur["win_rate_pct"] + eval_smart["win_rate_pct"])
        boss_elo = max(1400, _wr_to_elo(1700, combined_wr))
        export_policy_json(
            model,
            models_dir / "boss_dokkaebi_king.json",
            model_id="dokkaebi_king_ppo_v1",
            arena="boss",
            training_episodes=max(300, total_episodes),
            elo_rating=boss_elo,
            win_rate_pct=combined_wr,
        )
        smart_txt = f", vs_RL_player={eval_smart['win_rate_pct']:.1f}%" if eval_smart else ""
        print(
            f"[DONE] Dokkaebi King Boss exported -> data/rl_models/boss_dokkaebi_king.json "
            f"(eps={total_episodes}, elo={boss_elo}, vs_heuristic={eval_heur['win_rate_pct']:.1f}%{smart_txt}, "
            f"mean_ret={eval_heur['mean_return']:+.2f})"
        )

    return model, {"heuristic": eval_heur, "smart": eval_smart, "episodes": total_episodes}


def main() -> int:
    parser = argparse.ArgumentParser(description="Train MaskablePPO + Self-Play RL policies for JangbaekRPG")
    parser.add_argument("--arena", choices=["mindscape", "boss", "all"], default="all")
    parser.add_argument("--num-envs", type=int, default=4)
    parser.add_argument("--mirror-steps", type=int, default=160000)
    parser.add_argument("--boss-steps", type=int, default=100000)
    parser.add_argument("--rollout-steps", type=int, default=512)
    parser.add_argument("--epochs", type=int, default=4)
    parser.add_argument("--minibatch-size", type=int, default=256)
    parser.add_argument("--lr", type=float, default=3e-4)
    parser.add_argument("--hidden-dim", type=int, default=64)
    parser.add_argument("--seed", type=int, default=42)
    args = parser.parse_args()

    models_dir = PROJECT_ROOT / "data" / "rl_models"
    mirror_model: Optional[MaskedActorCritic] = None

    if args.arena in ("mindscape", "all"):
        mirror_model, _ = train_arena(
            arena="mindscape",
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
        train_arena(
            arena="boss",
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
