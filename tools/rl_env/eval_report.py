"""Unified Stage 2 & Stage 3 RL Evaluation & C++ Parity Report Generator.

Runs in a single command:
  - Stage 2A: Mindscape Mirror-Self progression (Random -> Stage 1..5 -> Champion)
  - Stage 2B: Head-to-head Self-Play verification (Champion vs earlier stages)
  - Stage 2C: Dokkaebi King Soeppul (boss) evaluation vs Heuristic & Trained RL Player
  - Stage 2D: Counterfactual Behavioral Probes (projectile, telegraph zone, low HP, range, wall)
  - Stage 3:  Exact Python (PyTorch) <-> Compiled C++ (`RLPolicyModel` via `--rl-env infer`) parity

Generates a single dual-audience Markdown report (`docs/code/rl_eval_report.md` by default):
  - Top sections: Human-friendly Korean executive summary, tables, ASCII action bars, and tuning advice.
  - Bottom collapsible `<details>` block: Canonical machine-readable JSON (`jangbaek_rl_eval_v1`)
    delimited by `<!-- RL_EVAL_REPORT_JSON_BEGIN -->` / `<!-- RL_EVAL_REPORT_JSON_END -->` for LLMs & CI.

Usage:
    python tools/rl_env/eval_report.py
    python tools/rl_env/eval_report.py --episodes 24 --parity-samples 48 --out docs/code/rl_eval_report.md
"""

from __future__ import annotations

import argparse
import datetime as dt_mod
import json
import math
import subprocess
import sys
import time
from pathlib import Path
from typing import Any, Dict, List, Optional, Tuple

import numpy as np
import torch

PROJECT_ROOT = Path(__file__).resolve().parents[2]
if str(PROJECT_ROOT) not in sys.path:
    sys.path.insert(0, str(PROJECT_ROOT))

from tools.rl_env.client import JangbaekRLProcess  # noqa: E402
from tools.rl_env.train_ppo import (  # noqa: E402
    SKILL_LOADOUTS,
    MaskedActorCritic,
    load_policy_from_json,
)

MIRROR_ACTION_NAMES = [
    "IdleStrafe",
    "ChaseMelee",
    "MeleeSlash",
    "DashEvade",
    "CastSkill0",
    "CastSkill1",
    "CastSkill2",
    "RetreatKite",
]

BOSS_ACTION_NAMES = [
    "IdleReposition",
    "ChaseAStar",
    "MeleeSlam",
    "FireballRing",
    "AoeTelegraph",
    "ChargeDash",
    "SummonMinions",
    "EnrageRoar",
]


def _get_git_head_short() -> str:
    try:
        out = subprocess.check_output(
            ["git", "rev-parse", "--short", "HEAD"],
            cwd=str(PROJECT_ROOT),
            stderr=subprocess.DEVNULL,
            text=True,
        ).strip()
        return out or "unknown"
    except Exception:
        return "unknown"


def _ascii_bar(pct: float, width: int = 16) -> str:
    filled = int(round(max(0.0, min(100.0, pct)) / 100.0 * width))
    return ("#" * filled) + ("-" * (width - filled))


def _compute_action_stats(counts: List[int], names: List[str]) -> Dict[str, Any]:
    total = sum(counts)
    if total <= 0:
        return {
            "total_actions": 0,
            "entropy": 0.0,
            "max_entropy": math.log(max(2, len(counts))),
            "normalized_entropy": 0.0,
            "dominant_action": names[0],
            "dominant_pct": 0.0,
            "mode_collapse": True,
            "distribution": {n: {"count": 0, "pct": 0.0} for n in names},
        }
    probs = [c / total for c in counts]
    ent = -sum(p * math.log(p) for p in probs if p > 1e-12)
    max_ent = math.log(len(counts))
    dom_idx = int(np.argmax(counts))
    dom_pct = 100.0 * counts[dom_idx] / total
    return {
        "total_actions": int(total),
        "entropy": round(ent, 4),
        "max_entropy": round(max_ent, 4),
        "normalized_entropy": round(ent / max(1e-9, max_ent), 4),
        "dominant_action": names[dom_idx],
        "dominant_pct": round(dom_pct, 1),
        "mode_collapse": bool(dom_pct >= 90.0),
        "distribution": {
            names[i]: {"count": int(counts[i]), "pct": round(100.0 * counts[i] / total, 1)}
            for i in range(len(names))
        },
    }


@torch.no_grad()
def _run_arena_eval(
    proc: JangbaekRLProcess,
    *,
    arena: str,
    model: Optional[MaskedActorCritic],
    episodes: int,
    seed_base: int,
    opponent_model: Optional[MaskedActorCritic] = None,
    player_mode: str = "heuristic_rush",
    reward_profile: str = "ingame_fun",
    deterministic: bool = True,
    collect_obs_limit: int = 0,
) -> Tuple[Dict[str, Any], List[Tuple[List[float], List[bool]]]]:
    """Evaluates a policy (or uniform masked random when model=None) over N episodes."""
    action_names = BOSS_ACTION_NAMES if arena == "boss" else MIRROR_ACTION_NAMES
    action_counts = [0] * len(action_names)
    rng = np.random.default_rng(seed_base)
    wins = 0
    losses = 0
    draws = 0
    returns: List[float] = []
    lengths: List[int] = []
    collected: List[Tuple[List[float], List[bool]]] = []
    mask_violations = 0
    loadout_scores: Dict[str, List[float]] = {}

    for ep in range(episodes):
        skills = SKILL_LOADOUTS[ep % len(SKILL_LOADOUTS)]
        loadout_key = "+".join(skills)
        lvl = 9 if arena == "boss" else (5 + (ep % 8))
        p_mode = "external" if opponent_model is not None else player_mode
        resp = proc.reset(
            arena=arena,
            seed=seed_base + ep,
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
        obs = list(resp["obs"])
        mask = list(resp["action_mask"])
        p_obs = list(resp["player_obs"])
        p_mask = list(resp["player_action_mask"])

        ep_ret = 0.0
        ep_len = 0
        while True:
            if len(collected) < collect_obs_limit and (ep_len % 3 == 0):
                collected.append((list(obs), list(mask)))

            if model is None:
                valid = [i for i, ok in enumerate(mask) if ok] or [0]
                act = int(rng.choice(valid))
            else:
                act_t, _, _, _ = model.get_action_and_value(
                    torch.tensor(obs, dtype=torch.float32).unsqueeze(0),
                    torch.tensor(mask, dtype=torch.bool).unsqueeze(0),
                    deterministic=deterministic,
                )
                act = int(act_t.item())

            if 0 <= act < len(mask) and not mask[act]:
                mask_violations += 1
            action_counts[act] += 1

            p_act: Optional[int] = None
            if opponent_model is not None:
                pa_t, _, _, _ = opponent_model.get_action_and_value(
                    torch.tensor(p_obs, dtype=torch.float32).unsqueeze(0),
                    torch.tensor(p_mask, dtype=torch.bool).unsqueeze(0),
                    deterministic=False,
                )
                p_act = int(pa_t.item())

            resp = proc.step(act, player_action=p_act)
            ep_ret += float(resp["reward"])
            ep_len += 1

            if resp["terminated"] or resp["truncated"]:
                w = resp["info"].get("winner", "draw")
                if w == "agent":
                    wins += 1
                    loadout_scores.setdefault(loadout_key, []).append(1.0)
                elif w == "player":
                    losses += 1
                    loadout_scores.setdefault(loadout_key, []).append(0.0)
                else:
                    draws += 1
                    loadout_scores.setdefault(loadout_key, []).append(0.5)
                break

            obs = list(resp["obs"])
            mask = list(resp["action_mask"])
            p_obs = list(resp["player_obs"])
            p_mask = list(resp["player_action_mask"])

        returns.append(ep_ret)
        lengths.append(ep_len)

    win_rate = 100.0 * (wins + 0.5 * draws) / max(1, episodes)
    loadout_wr = {
        k: round(100.0 * float(np.mean(v)), 1) for k, v in sorted(loadout_scores.items())
    }
    summary = {
        "episodes": episodes,
        "wins": wins,
        "losses": losses,
        "draws": draws,
        "win_rate_pct": round(win_rate, 1),
        "mean_return": round(float(np.mean(returns)), 3),
        "std_return": round(float(np.std(returns)), 3),
        "mean_steps": round(float(np.mean(lengths)), 1),
        "mask_violations": mask_violations,
        "loadout_win_rates": loadout_wr,
        "action_stats": _compute_action_stats(action_counts, action_names),
    }
    return summary, collected


@torch.no_grad()
def _run_counterfactual_probes(
    mirror_model: Optional[MaskedActorCritic],
    boss_model: Optional[MaskedActorCritic],
) -> List[Dict[str, Any]]:
    """Controlled counterfactual perturbations verifying the MLP attends to expanded features."""
    probes: List[Dict[str, Any]] = []

    def _eval_probe(
        probe_id: str,
        arena: str,
        title_ko: str,
        model: MaskedActorCritic,
        base_obs: np.ndarray,
        pert_obs: np.ndarray,
        names: List[str],
        watch_actions: List[str],
        mask: Optional[List[bool]] = None,
    ) -> Dict[str, Any]:
        b_logits = model.actor_logits(torch.from_numpy(base_obs).unsqueeze(0)).squeeze(0)
        p_logits = model.actor_logits(torch.from_numpy(pert_obs).unsqueeze(0)).squeeze(0)
        if mask is not None:
            m_t = torch.tensor(mask, dtype=torch.bool)
            b_logits = b_logits.masked_fill(~m_t, -1e9)
            p_logits = p_logits.masked_fill(~m_t, -1e9)
        b_prob = torch.softmax(b_logits, dim=-1).numpy()
        p_prob = torch.softmax(p_logits, dim=-1).numpy()
        l1_shift = float(0.5 * np.sum(np.abs(p_prob - b_prob)))

        watch_deltas: Dict[str, Dict[str, float]] = {}
        for aname in watch_actions:
            idx = names.index(aname)
            watch_deltas[aname] = {
                "before_pct": round(float(b_prob[idx] * 100.0), 1),
                "after_pct": round(float(p_prob[idx] * 100.0), 1),
                "delta_pct": round(float((p_prob[idx] - b_prob[idx]) * 100.0), 1),
            }

        b_top = int(np.argmax(b_prob))
        p_top = int(np.argmax(p_prob))
        return {
            "id": probe_id,
            "arena": arena,
            "title": title_ko,
            "before_top_action": names[b_top],
            "before_top_pct": round(float(b_prob[b_top] * 100.0), 1),
            "after_top_action": names[p_top],
            "after_top_pct": round(float(p_prob[p_top] * 100.0), 1),
            "l1_policy_shift": round(l1_shift, 4),
            "responsive": bool(l1_shift >= 0.03),
            "watch_actions": watch_deltas,
        }

    if mirror_model is not None and mirror_model.obs_dim == 30:
        # Canonical balanced mid-range Mirror-Self state
        base = np.zeros(30, dtype=np.float32)
        base[0] = 0.80  # self_hp
        base[1] = 0.80  # self_mp
        base[2] = 0.80  # self_en
        base[3] = 0.00  # self_shield
        base[4] = 0.80  # opp_hp
        base[5] = 0.80  # opp_mp
        base[6] = 0.80  # opp_en
        base[7] = 0.35  # dist_norm (~112px)
        base[8] = -1.0  # dir_x
        base[9] = 0.0   # dir_y
        base[12:18] = [1.0, 1.0, 1.0, 0.5, 1.0, 1.0]  # melee/dash/skills ready
        base[26:30] = [1.0, 1.0, 1.0, 1.0]  # all walls clear

        # 1. Projectile incoming head-on
        p_proj = base.copy()
        p_proj[18] = -1.0
        p_proj[19] = 0.0
        p_proj[20] = 0.95  # proj_proximity
        p_proj[21] = 1.00  # proj_approaching
        probes.append(
            _eval_probe(
                "mirror_projectile_threat",
                "mindscape",
                "투사체 정면 접근 반응 (proj_prox 0→0.95)",
                mirror_model,
                base,
                p_proj,
                MIRROR_ACTION_NAMES,
                ["DashEvade", "RetreatKite", "IdleStrafe"],
            )
        )

        # 2. Telegraph AoE zone danger
        p_zone = base.copy()
        p_zone[22] = 0.0
        p_zone[23] = 0.0
        p_zone[24] = 0.95  # zone_urgency
        p_zone[25] = 1.00  # zone_in_danger
        probes.append(
            _eval_probe(
                "mirror_telegraph_danger",
                "mindscape",
                "예고 장판 위험 구역 반응 (zone_in_danger 0→1)",
                mirror_model,
                base,
                p_zone,
                MIRROR_ACTION_NAMES,
                ["DashEvade", "RetreatKite", "ChaseMelee"],
            )
        )

        # 3. Low HP recovery trigger
        p_lowhp = base.copy()
        p_lowhp[0] = 0.18  # self_hp 18%
        probes.append(
            _eval_probe(
                "mirror_low_hp_recovery",
                "mindscape",
                "저체력 회복/방어 반응 (self_hp 80%→18%)",
                mirror_model,
                base,
                p_lowhp,
                MIRROR_ACTION_NAMES,
                ["CastSkill2", "DashEvade", "RetreatKite"],
            )
        )

        # 4. Far vs Close distance combat adaptation
        p_far = base.copy()
        p_far[7] = 0.92
        p_close = base.copy()
        p_close[7] = 0.11
        probes.append(
            _eval_probe(
                "mirror_range_adaptation",
                "mindscape",
                "교전 거리 적응 (원거리 294px → 근접 35px)",
                mirror_model,
                p_far,
                p_close,
                MIRROR_ACTION_NAMES,
                ["MeleeSlash", "CastSkill0", "ChaseMelee"],
            )
        )

        # 5. Cornered wall awareness
        p_wall = base.copy()
        p_wall[26:30] = [0.05, 0.05, 0.05, 1.0]
        probes.append(
            _eval_probe(
                "mirror_wall_awareness",
                "mindscape",
                "벽/구석 인지 반응 (wall_N/S/W 1.0→0.05)",
                mirror_model,
                base,
                p_wall,
                MIRROR_ACTION_NAMES,
                ["ChaseMelee", "DashEvade", "RetreatKite"],
            )
        )

    if boss_model is not None and boss_model.obs_dim == 24:
        b_base = np.zeros(24, dtype=np.float32)
        b_base[0] = 0.85  # hp_ratio
        b_base[1] = 0.0   # enraged
        b_base[2] = 0.65  # dist_norm (~234px)
        b_base[3] = 0.0
        b_base[4] = 1.0
        b_base[5] = 0.85  # player_hp
        b_base[8:13] = [1.0, 1.0, 1.0, 1.0, 1.0]
        b_base[13] = 0.0
        b_base[20:24] = [1.0, 1.0, 1.0, 1.0]

        # Boss Far vs Close (with MeleeSlam valid)
        b_close = b_base.copy()
        b_close[2] = 0.14  # ~50px
        probes.append(
            _eval_probe(
                "boss_range_adaptation",
                "boss",
                "보스 거리 적응 (원거리 234px → 근접 50px)",
                boss_model,
                b_base,
                b_close,
                BOSS_ACTION_NAMES,
                ["MeleeSlam", "FireballRing", "ChargeDash"],
                mask=[True, True, True, True, True, True, True, False],
            )
        )

        # Boss Phase 2 Enrage trigger availability
        b_low = b_base.copy()
        b_low[0] = 0.42
        b_low[13] = 1.0
        probes.append(
            _eval_probe(
                "boss_enrage_readiness",
                "boss",
                "보스 저체력 광폭화 인지 (hp 85%→42%, can_enrage=1)",
                boss_model,
                b_base,
                b_low,
                BOSS_ACTION_NAMES,
                ["EnrageRoar", "AoeTelegraph", "FireballRing"],
                mask=[True, True, False, True, True, True, True, True],
            )
        )

    return probes


@torch.no_grad()
def _run_cpp_parity_checks(
    proc: JangbaekRLProcess,
    model_paths: List[Path],
    collected_obs_by_arena: Dict[str, List[Tuple[List[float], List[bool]]]],
    num_samples: int,
) -> List[Dict[str, Any]]:
    """Verifies exact numerical & argmax parity between PyTorch and compiled C++ `RLPolicyModel`."""
    rng = np.random.default_rng(2026)
    results: List[Dict[str, Any]] = []

    for mpath in model_paths:
        rel_path = mpath.relative_to(PROJECT_ROOT).as_posix()
        meta_raw = json.loads(mpath.read_text(encoding="utf-8"))
        arena = str(meta_raw.get("arena", "mindscape"))
        pt_model = load_policy_from_json(mpath)
        obs_dim = pt_model.obs_dim
        act_dim = pt_model.action_dim

        # Mix real rollout states + random boundary observations + tricky masks
        real_pool = collected_obs_by_arena.get(arena, [])
        test_cases: List[Tuple[List[float], List[bool]]] = []
        for o, mk in real_pool[: max(0, num_samples // 2)]:
            if len(o) == obs_dim and len(mk) == act_dim:
                test_cases.append((o, mk))

        while len(test_cases) < num_samples:
            o = rng.uniform(-1.0, 1.0, size=(obs_dim,)).astype(np.float32).tolist()
            # Ensure at least 1 valid action; periodically test single-action masks
            if len(test_cases) % 5 == 0:
                mk = [False] * act_dim
                mk[int(rng.integers(0, act_dim))] = True
            else:
                mk = [bool(x) for x in rng.choice([True, False], size=act_dim, p=[0.65, 0.35])]
                if not any(mk):
                    mk[int(rng.integers(0, act_dim))] = True
            test_cases.append((o, mk))

        max_abs_diff = 0.0
        sum_abs_diff = 0.0
        argmax_matches = 0
        cpp_mask_violations = 0
        t0 = time.perf_counter()

        for o, mk in test_cases:
            pt_logits = pt_model.actor_logits(torch.tensor(o, dtype=torch.float32).unsqueeze(0)).squeeze(0)
            mk_t = torch.tensor(mk, dtype=torch.bool)
            pt_masked = pt_logits.masked_fill(~mk_t, -1e9)
            pt_act = int(pt_masked.argmax().item())
            pt_logits_np = pt_logits.numpy()

            cpp_resp = proc.infer(rel_path, o, action_mask=mk, temperature=0.0)
            cpp_logits_np = np.asarray(cpp_resp["logits"], dtype=np.float32)
            cpp_act = int(cpp_resp["action"])

            diff = float(np.max(np.abs(pt_logits_np - cpp_logits_np)))
            max_abs_diff = max(max_abs_diff, diff)
            sum_abs_diff += float(np.mean(np.abs(pt_logits_np - cpp_logits_np)))
            if cpp_act == pt_act:
                argmax_matches += 1
            if 0 <= cpp_act < len(mk) and not mk[cpp_act]:
                cpp_mask_violations += 1

        elapsed_ms = (time.perf_counter() - t0) * 1000.0
        match_pct = 100.0 * argmax_matches / max(1, len(test_cases))
        passed = (max_abs_diff < 1e-4) and (argmax_matches == len(test_cases)) and (cpp_mask_violations == 0)

        results.append(
            {
                "model_file": rel_path,
                "model_id": meta_raw.get("model_id", mpath.stem),
                "arena": arena,
                "obs_dim": obs_dim,
                "action_dim": act_dim,
                "training_episodes": int(meta_raw.get("training_episodes", 0)),
                "elo_rating": int(meta_raw.get("elo_rating", 1200)),
                "samples_tested": len(test_cases),
                "max_abs_logit_diff": round(max_abs_diff, 7),
                "mean_abs_logit_diff": round(sum_abs_diff / max(1, len(test_cases)), 7),
                "greedy_argmax_match_pct": round(match_pct, 2),
                "cpp_mask_violations": cpp_mask_violations,
                "ipc_avg_ms": round(elapsed_ms / max(1, len(test_cases)), 3),
                "status": "PASS" if passed else "FAIL",
            }
        )

    return results


def _build_checks_and_recommendations(report_data: Dict[str, Any]) -> Tuple[str, List[Dict[str, Any]], List[str]]:
    checks: List[Dict[str, Any]] = []
    recs: List[str] = []

    # 1. C++ Parity Check
    parity = report_data["cpp_parity"]
    all_parity_ok = bool(parity) and all(p["status"] == "PASS" for p in parity)
    worst_diff = max((p["max_abs_logit_diff"] for p in parity), default=1.0)
    total_cpp_viol = sum(p["cpp_mask_violations"] for p in parity)
    checks.append(
        {
            "id": "cpp_inference_parity",
            "title": "Python(PyTorch) ↔ C++ RLPolicyModel 수치·마스킹 일치성",
            "status": "PASS" if all_parity_ok else "FAIL",
            "metric": f"max_diff={worst_diff:.2e}, mask_violations={total_cpp_viol} ({len(parity)} models)",
            "threshold": "max_diff < 1e-4, argmax 100%, violations == 0",
        }
    )
    if not all_parity_ok:
        recs.append("C++ 추론기(`RLPolicyModel.cpp`)와 PyTorch 익스포터 간 가중치/활성화 불일치가 발견되었습니다. 즉시 레이어 차원과 JSON 직렬화를 점검하세요.")

    # 2. Mindscape Champion vs Random & Heuristic
    ms_prog = {r["name"]: r for r in report_data["mindscape"]["progression"]}
    champ = ms_prog.get("mirror_policy")
    rand_b = ms_prog.get("random_baseline")
    if champ and rand_b:
        wr_champ = champ["win_rate_pct"]
        wr_rand = rand_b["win_rate_pct"]
        lift = round(wr_champ - wr_rand, 1)
        st = "PASS" if (wr_champ >= 60.0 and lift >= 35.0) else ("WARN" if wr_champ > wr_rand + 15.0 else "FAIL")
        checks.append(
            {
                "id": "mindscape_champion_strength",
                "title": "심상 거울 자아 챔피언 승률 (vs C++ 전술 휴리스틱)",
                "status": st,
                "metric": f"Champion {wr_champ:.1f}% vs Random {wr_rand:.1f}% (Δ{lift:+.1f}%p, ret={champ['mean_return']:+.2f})",
                "threshold": "Champion >= 60% and lift >= +35%p over Random",
            }
        )
        if st != "PASS":
            recs.append("심상 거울 자아의 대 휴리스틱 승률이 목표치(60%) 미만입니다. `--mirror-steps`를 늘리거나 1단계 커리큘럼 비율을 높이세요.")

        # 3. Mode collapse check on Champion
        mc = champ["action_stats"]["mode_collapse"]
        norm_ent = champ["action_stats"]["normalized_entropy"]
        dom_a = champ["action_stats"]["dominant_action"]
        dom_p = champ["action_stats"]["dominant_pct"]
        ent_st = "FAIL" if mc else ("PASS" if norm_ent >= 0.35 else "WARN")
        checks.append(
            {
                "id": "mindscape_action_diversity",
                "title": "심상 거울 자아 액션 다양성 (Mode Collapse 방지)",
                "status": ent_st,
                "metric": f"norm_entropy={norm_ent:.2f}, top={dom_a} ({dom_p:.1f}%)",
                "threshold": "dominant < 90% and norm_entropy >= 0.35",
            }
        )
        if ent_st != "PASS":
            recs.append(f"심상 거울 자아의 `{dom_a}` 비중({dom_p:.1f}%)이 높습니다. `train_ppo.py`의 엔트로피 계수(`ent_coef`)를 소폭 상향하거나 행동 보상을 조정하세요.")

    # 4. Self-Play Champion vs Stage 1 Head-to-Head
    h2h = report_data["mindscape"].get("head_to_head", [])
    if h2h:
        champ_vs_s1 = h2h[0]
        h_wr = champ_vs_s1["win_rate_pct"]
        h_st = "PASS" if h_wr >= 55.0 else ("WARN" if h_wr >= 45.0 else "FAIL")
        checks.append(
            {
                "id": "mindscape_selfplay_progression",
                "title": "심상 Self-Play 세대 진화 (Champion vs Stage 1)",
                "status": h_st,
                "metric": f"Champion win%={h_wr:.1f}% (W:{champ_vs_s1['wins']} L:{champ_vs_s1['losses']} D:{champ_vs_s1['draws']})",
                "threshold": "Champion vs Stage 1 >= 55%",
            }
        )
        if h_st != "PASS":
            recs.append("Champion이 Stage 1 대비 압도적 우위를 보이지 못했습니다. Self-Play 풀 크기나 후반부 학습 스텝을 확장해 보세요.")

    # 5. Boss evaluation
    boss_matchups = {m["opponent"]: m for m in report_data["boss"]["matchups"]}
    boss_vs_rl = boss_matchups.get("trained_rl_player")
    boss_vs_heur = boss_matchups.get("heuristic_rush")
    boss_vs_kite = boss_matchups.get("heuristic_kite")
    if boss_vs_rl or boss_vs_heur or boss_vs_kite:
        best_wr = max(
            boss_vs_rl["win_rate_pct"] if boss_vs_rl else 0.0,
            boss_vs_heur["win_rate_pct"] if boss_vs_heur else 0.0,
            boss_vs_kite["win_rate_pct"] if boss_vs_kite else 0.0,
        )
        b_st = "PASS" if best_wr >= 45.0 else ("WARN" if best_wr >= 20.0 else "FAIL")
        parts = []
        if boss_vs_heur:
            parts.append(f"vs_Rush(Lv9)={boss_vs_heur['win_rate_pct']:.1f}%")
        if boss_vs_kite:
            parts.append(f"vs_Kite(Lv9)={boss_vs_kite['win_rate_pct']:.1f}%")
        if boss_vs_rl:
            parts.append(f"vs_RL(Lv9)={boss_vs_rl['win_rate_pct']:.1f}%")
        checks.append(
            {
                "id": "boss_combat_competence",
                "title": "대도깨비 왕 쇠뿔 전투 수행력 (boss_dokkaebi_king)",
                "status": b_st,
                "metric": ", ".join(parts),
                "threshold": "최소 1개 기준선 이상 승률 >= 45%",
            }
        )
        if boss_vs_heur and boss_vs_heur["win_rate_pct"] < 30.0:
            recs.append(
                "대도깨비 왕은 RL 플레이어 상대로는 강하지만 근접 맞딜형 휴리스틱 상대로는 승률이 낮습니다. "
                "휴리스틱 상대 비중을 높이거나 근접 강타(`MeleeSlam`)·돌진(`ChargeDash`) 적중 보상을 강화하면 균형 잡힌 보스 AI가 됩니다."
            )

    # 6. Counterfactual Probe Responsiveness
    probes = report_data["behavioral_probes"]
    if probes:
        resp_cnt = sum(1 for p in probes if p["responsive"])
        p_st = "PASS" if resp_cnt >= max(1, len(probes) - 2) else ("WARN" if resp_cnt >= 2 else "FAIL")
        checks.append(
            {
                "id": "counterfactual_feature_sensitivity",
                "title": "확장 관측 특징(투사체·장판·체력·거리·벽) 반응성 프로브",
                "status": p_st,
                "metric": f"{resp_cnt}/{len(probes)} 프로브에서 유의미한 정책 변화 (L1 >= 0.03)",
                "threshold": f">= {max(1, len(probes) - 2)}/{len(probes)} 프로브 반응",
            }
        )
        unresponsive = [p["id"] for p in probes if not p["responsive"]]
        if unresponsive:
            recs.append(f"반응도가 낮은 프로브({', '.join(unresponsive)})의 상황이 학습 중 충분히 자주 발생하도록 에피소드 다양화 또는 보상 가중치 보강을 검토하세요.")

    if not recs:
        recs.append("모든 2·3단계 정량/정합성 기준을 통과했습니다. 이제 `JangbaekRPG.exe` 인게임 A/B 체감 테스트로 재미와 난이도 곡선을 미세 조정하세요.")

    statuses = [c["status"] for c in checks]
    if "FAIL" in statuses:
        overall = "FAIL"
    elif "WARN" in statuses:
        overall = "WARN"
    else:
        overall = "PASS"
    return overall, checks, recs


def _render_dual_markdown(report: Dict[str, Any]) -> str:
    verdict = report["verdict"]
    badge = {"PASS": "✅ PASS", "WARN": "⚠️ WARN", "FAIL": "❌ FAIL"}.get(verdict, verdict)
    meta = report["meta"]

    lines: List[str] = []
    lines.append("# 장백비록 RL 정책 종합 평가 & C++ 추론 정합성 리포트")
    lines.append("")
    lines.append(
        f"> **종합 판정**: **{badge}** | **생성 시각**: `{meta['generated_at']}` | "
        f"**Git HEAD**: `{meta['git_commit']}` | **관측 규격**: `Mindscape {meta['mirror_obs_dim']}d→{meta['mirror_action_dim']}a`, "
        f"`Boss {meta['boss_obs_dim']}d→{meta['boss_action_dim']}a`"
    )
    lines.append("")
    lines.append(
        "이 문서는 **사람과 LLM이 동일한 단일 파일로 평가 결과를 즉시 파악**할 수 있도록 설계되었습니다. "
        "상단은 시각화 표·ASCII 분포·진단 요약을 제공하며, 하단 `<details>` 블록에 LLM/CI용 정규 JSON 스냅샷(`jangbaek_rl_eval_v1`)을 포함합니다."
    )
    lines.append("")

    # Section 1: Checks & Recommendations
    lines.append("## 1. 종합 검증 체크리스트 및 진단 권고")
    lines.append("")
    lines.append("| 상태 | 항목 | 측정 결과 | 통과 기준 |")
    lines.append("| :---: | :--- | :--- | :--- |")
    st_icon = {"PASS": "✅ PASS", "WARN": "⚠️ WARN", "FAIL": "❌ FAIL"}
    for chk in report["checks"]:
        lines.append(
            f"| {st_icon.get(chk['status'], chk['status'])} | {chk['title']} | `{chk['metric']}` | {chk['threshold']} |"
        )
    lines.append("")
    lines.append("### 핵심 해석 및 다음 조치 권고")
    for rec in report["recommendations"]:
        lines.append(f"- {rec}")
    lines.append("")

    # Section 2: Stage 3 C++ Parity
    lines.append("## 2. [3단계] Python(PyTorch) ↔ 실제 C++ `RLPolicyModel` 추론 정합성")
    lines.append("")
    lines.append(
        "`JangbaekRPG.exe --rl-env`의 `infer` IPC 명령으로 실제 컴파일된 C++ MLP 추론기와 PyTorch 출력 로짓·마스킹 Argmax를 직접 대조한 결과입니다."
    )
    lines.append("")
    lines.append("| 모델 파일 | 아레나 | 차원 | 검증 샘플 | 최대 로짓 오차 | Argmax 일치율 | 마스킹 위반 | 판정 |")
    lines.append("| :--- | :---: | :---: | :---: | :---: | :---: | :---: | :---: |")
    for p in report["cpp_parity"]:
        lines.append(
            f"| `{p['model_file']}` | `{p['arena']}` | `{p['obs_dim']}d→{p['action_dim']}a` | {p['samples_tested']} | "
            f"`{p['max_abs_logit_diff']:.2e}` | `{p['greedy_argmax_match_pct']:.1f}%` | `{p['cpp_mask_violations']}` | {st_icon.get(p['status'], p['status'])} |"
        )
    lines.append("")

    # Section 3: Stage 2 Mindscape
    lines.append("## 3. [2단계] 심상 거울 자아 (`mindscape`) 성능 및 행동 분포")
    lines.append("")
    lines.append("### 3.1 단계별 성장 곡선 (vs C++ 전술 휴리스틱)")
    lines.append("")
    lines.append("| 정책 | Elo (메타) | 승/패/무 | 승률 | 평균 리턴 | 평균 스텝 | 정규화 엔트로피 | 최다 액션 |")
    lines.append("| :--- | :---: | :---: | :---: | :---: | :---: | :---: | :--- |")
    for row in report["mindscape"]["progression"]:
        ast = row["action_stats"]
        elo_txt = str(row["elo_rating"]) if row.get("elo_rating") is not None else "-"
        lines.append(
            f"| `{row['name']}` | {elo_txt} | `{row['wins']}/{row['losses']}/{row['draws']}` | "
            f"**{row['win_rate_pct']:.1f}%** | `{row['mean_return']:+.2f}` | `{row['mean_steps']:.1f}` | "
            f"`{ast['normalized_entropy']:.2f}` | `{ast['dominant_action']}` ({ast['dominant_pct']:.1f}%) |"
        )
    lines.append("")

    if report["mindscape"]["head_to_head"]:
        lines.append("### 3.2 Self-Play 세대 간 대결 (Champion vs 초기 세대)")
        lines.append("")
        lines.append("| 매치업 | 승/패/무 | Champion 승률 | 평균 리턴 | 평균 스텝 |")
        lines.append("| :--- | :---: | :---: | :---: | :---: |")
        for h in report["mindscape"]["head_to_head"]:
            lines.append(
                f"| `{h['matchup']}` | `{h['wins']}/{h['losses']}/{h['draws']}` | "
                f"**{h['win_rate_pct']:.1f}%** | `{h['mean_return']:+.2f}` | `{h['mean_steps']:.1f}` |"
            )
        lines.append("")

    # Champion Action Bar Chart
    champ_row = next((r for r in report["mindscape"]["progression"] if r["name"] == "mirror_policy"), None)
    if champ_row:
        lines.append("### 3.3 심상 챔피언 (`mirror_policy.json`) 8종 액션 분포")
        lines.append("")
        lines.append("```text")
        for aname in MIRROR_ACTION_NAMES:
            d = champ_row["action_stats"]["distribution"][aname]
            lines.append(f"  {aname:<13s} | {_ascii_bar(d['pct'])} | {d['pct']:5.1f}% ({d['count']})")
        lines.append("```")
        lines.append("")

    # Section 4: Stage 2 Boss
    lines.append("## 4. [2단계] 대도깨비 왕 쇠뿔 (`boss_dokkaebi_king.json`) 평가")
    lines.append("")
    lines.append("| 상대 플레이어 | 승/패/무 | 보스 승률 | 평균 리턴 | 평균 스텝 | 정규화 엔트로피 | 최다 액션 |")
    lines.append("| :--- | :---: | :---: | :---: | :---: | :---: | :--- |")
    for m in report["boss"]["matchups"]:
        ast = m["action_stats"]
        lines.append(
            f"| `{m['opponent']}` | `{m['wins']}/{m['losses']}/{m['draws']}` | **{m['win_rate_pct']:.1f}%** | "
            f"`{m['mean_return']:+.2f}` | `{m['mean_steps']:.1f}` | `{ast['normalized_entropy']:.2f}` | "
            f"`{ast['dominant_action']}` ({ast['dominant_pct']:.1f}%) |"
        )
    lines.append("")

    if report["boss"]["matchups"]:
        primary_boss = report["boss"]["matchups"][-1]
        lines.append(f"### 4.1 보스 8종 액션 분포 (`{primary_boss['opponent']}` 대전 기준)")
        lines.append("")
        lines.append("```text")
        for aname in BOSS_ACTION_NAMES:
            d = primary_boss["action_stats"]["distribution"][aname]
            lines.append(f"  {aname:<15s} | {_ascii_bar(d['pct'])} | {d['pct']:5.1f}% ({d['count']})")
        lines.append("```")
        lines.append("")

    # Section 5: Behavioral Counterfactual Probes
    lines.append("## 5. [2단계] 상황별 반응성 프로브 (Counterfactual Probes)")
    lines.append("")
    lines.append("동일한 기준 상태에서 **특정 관측 특징(투사체·장판·체력·거리·벽)만 변화**시켰을 때 정책 확률 분포가 얼마나 민감하게 반응하는지 검증합니다.")
    lines.append("")
    lines.append("| 아레나 | 시나리오 | 변화 전 최우선 액션 | 변화 후 최우선 액션 | L1 정책 변화량 | 주요 액션 확률 변화 |")
    lines.append("| :---: | :--- | :--- | :--- | :---: | :--- |")
    for pr in report["behavioral_probes"]:
        w_str = ", ".join(
            f"`{k}` {v['before_pct']:.1f}%→{v['after_pct']:.1f}% ({v['delta_pct']:+.1f}%p)"
            for k, v in pr["watch_actions"].items()
        )
        mark = "✅" if pr["responsive"] else "⚠️"
        lines.append(
            f"| `{pr['arena']}` | {pr['title']} | `{pr['before_top_action']}` ({pr['before_top_pct']:.1f}%) | "
            f"`{pr['after_top_action']}` ({pr['after_top_pct']:.1f}%) | {mark} `{pr['l1_policy_shift']:.3f}` | {w_str} |"
        )
    lines.append("")

    # Section 6: Canonical LLM JSON Snapshot
    lines.append("---")
    lines.append("")
    lines.append("<details>")
    lines.append("<summary>🤖 LLM / 자동화 파이프라인용 정규 JSON 데이터 (jangbaek_rl_eval_v1)</summary>")
    lines.append("")
    lines.append("<!-- RL_EVAL_REPORT_JSON_BEGIN -->")
    lines.append("```json")
    lines.append(json.dumps(report, ensure_ascii=False, indent=2))
    lines.append("```")
    lines.append("<!-- RL_EVAL_REPORT_JSON_END -->")
    lines.append("")
    lines.append("</details>")
    lines.append("")

    return "\n".join(lines)


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Unified Stage 2 (Policy Quality & Probes) + Stage 3 (C++ Parity) RL Evaluation Report"
    )
    parser.add_argument("--episodes", type=int, default=20, help="Episodes per arena evaluation benchmark")
    parser.add_argument("--parity-samples", type=int, default=48, help="Observations tested per model for PyTorch<->C++ parity")
    parser.add_argument(
        "--out",
        type=str,
        default="docs/code/rl_eval_report.md",
        help="Output dual-audience Markdown report path (relative to repo root or absolute)",
    )
    parser.add_argument("--models-dir", type=str, default="data/rl_models", help="Directory containing exported *.json models")
    parser.add_argument("--mode", choices=["ingame_fun", "balance_qa"], default="ingame_fun", help="Evaluation track mode")
    parser.add_argument("--strict", action="store_true", help="Exit with code 2 if overall policy quality verdict is FAIL")
    args = parser.parse_args()

    models_dir = Path(args.models_dir)
    if not models_dir.is_absolute():
        models_dir = PROJECT_ROOT / models_dir
    out_path = Path(args.out)
    if not out_path.is_absolute():
        out_path = PROJECT_ROOT / out_path

    if not models_dir.exists():
        print(f"[ERROR] Models directory not found: {models_dir}", file=sys.stderr)
        return 1

    model_paths = sorted(models_dir.glob("*.json"))
    if not model_paths:
        print(f"[ERROR] No *.json RL models found in {models_dir}", file=sys.stderr)
        return 1

    t_start = time.perf_counter()
    print(f"=== [RL Eval Report] Starting unified Stage 2 & 3 verification ({len(model_paths)} models, {args.episodes} eps/bench) ===")

    collected_obs: Dict[str, List[Tuple[List[float], List[bool]]]] = {"mindscape": [], "boss": []}
    mindscape_progression: List[Dict[str, Any]] = []
    mindscape_h2h: List[Dict[str, Any]] = []
    boss_matchups: List[Dict[str, Any]] = []

    loaded_models: Dict[str, MaskedActorCritic] = {}
    model_metas: Dict[str, Dict[str, Any]] = {}
    for mp in model_paths:
        model_metas[mp.stem] = json.loads(mp.read_text(encoding="utf-8"))
        loaded_models[mp.stem] = load_policy_from_json(mp)

    with JangbaekRLProcess() as proc:
        handshake = proc.ping()

        # --- Stage 2A: Mindscape Progression ---
        print("[1/5] Running Mindscape progression benchmark (Random -> Stage 1..5 -> Champion)...")
        rand_res, rand_obs = _run_arena_eval(
            proc, arena="mindscape", model=None, episodes=args.episodes, seed_base=7100, collect_obs_limit=16
        )
        collected_obs["mindscape"].extend(rand_obs)
        rand_res["name"] = "random_baseline"
        rand_res["elo_rating"] = None
        mindscape_progression.append(rand_res)

        stage_order = [
            k for k in ["mirror_stage1", "mirror_stage2", "mirror_stage3", "mirror_stage4", "mirror_stage5", "mirror_policy"]
            if k in loaded_models
        ]
        for name in stage_order:
            res, obs_samples = _run_arena_eval(
                proc,
                arena="mindscape",
                model=loaded_models[name],
                episodes=args.episodes,
                seed_base=7100,  # Common Random Numbers for apples-to-apples stage comparison
                player_mode="heuristic_rush",
                reward_profile=args.mode,
                deterministic=True,
                collect_obs_limit=24 if name == "mirror_policy" else 8,
            )
            collected_obs["mindscape"].extend(obs_samples)
            res["name"] = name
            res["elo_rating"] = model_metas[name].get("elo_rating")
            mindscape_progression.append(res)
            print(f"      - {name:<16s} | rush_win%={res['win_rate_pct']:5.1f}% | ret={res['mean_return']:+6.2f}")

        if "mirror_policy" in loaded_models:
            k_res, k_obs = _run_arena_eval(
                proc,
                arena="mindscape",
                model=loaded_models["mirror_policy"],
                episodes=args.episodes,
                seed_base=7500,
                player_mode="heuristic_kite",
                reward_profile=args.mode,
                deterministic=True,
                collect_obs_limit=16,
            )
            collected_obs["mindscape"].extend(k_obs)
            k_res["name"] = "mirror_policy_vs_kite"
            k_res["elo_rating"] = model_metas["mirror_policy"].get("elo_rating")
            mindscape_progression.append(k_res)
            print(f"      - mirror_vs_kite   | kite_win%={k_res['win_rate_pct']:5.1f}% | ret={k_res['mean_return']:+6.2f}")

        # --- Stage 2B: Self-Play Head-to-Head ---
        print("[2/5] Running Mindscape Self-Play head-to-head matchups...")
        if "mirror_policy" in loaded_models:
            for opp_name in ["mirror_stage1", "mirror_stage3"]:
                if opp_name in loaded_models:
                    h_res, _ = _run_arena_eval(
                        proc,
                        arena="mindscape",
                        model=loaded_models["mirror_policy"],
                        opponent_model=loaded_models[opp_name],
                        episodes=args.episodes,
                        seed_base=7800 if opp_name == "mirror_stage1" else 7900,
                        deterministic=True,
                    )
                    h_res["matchup"] = f"mirror_policy vs {opp_name}"
                    mindscape_h2h.append(h_res)
                    print(f"      - {h_res['matchup']:<32s} | win%={h_res['win_rate_pct']:5.1f}%")

        # --- Stage 2C: Boss Evaluation ---
        print("[3/5] Running Dokkaebi King Boss arena evaluation...")
        if "boss_dokkaebi_king" in loaded_models:
            b_heur, b_obs1 = _run_arena_eval(
                proc,
                arena="boss",
                model=loaded_models["boss_dokkaebi_king"],
                opponent_model=None,
                player_mode="heuristic_rush",
                reward_profile=args.mode,
                episodes=args.episodes,
                seed_base=8100,
                deterministic=True,
                collect_obs_limit=16,
            )
            collected_obs["boss"].extend(b_obs1)
            b_heur["opponent"] = "heuristic_rush"
            boss_matchups.append(b_heur)
            print(f"      - boss vs heuristic_rush (Lv9)   | win%={b_heur['win_rate_pct']:5.1f}% | ret={b_heur['mean_return']:+6.2f}")

            b_kite, b_obs_k = _run_arena_eval(
                proc,
                arena="boss",
                model=loaded_models["boss_dokkaebi_king"],
                opponent_model=None,
                player_mode="heuristic_kite",
                reward_profile=args.mode,
                episodes=args.episodes,
                seed_base=8150,
                deterministic=True,
                collect_obs_limit=16,
            )
            collected_obs["boss"].extend(b_obs_k)
            b_kite["opponent"] = "heuristic_kite"
            boss_matchups.append(b_kite)
            print(f"      - boss vs heuristic_kite (Lv9)   | win%={b_kite['win_rate_pct']:5.1f}% | ret={b_kite['mean_return']:+6.2f}")

            if "mirror_policy" in loaded_models:
                b_rl, b_obs2 = _run_arena_eval(
                    proc,
                    arena="boss",
                    model=loaded_models["boss_dokkaebi_king"],
                    opponent_model=loaded_models["mirror_policy"],
                    reward_profile=args.mode,
                    episodes=args.episodes,
                    seed_base=8200,
                    deterministic=True,
                    collect_obs_limit=16,
                )
                collected_obs["boss"].extend(b_obs2)
                b_rl["opponent"] = "trained_rl_player"
                boss_matchups.append(b_rl)
                print(f"      - boss vs trained_rl (Lv9)       | win%={b_rl['win_rate_pct']:5.1f}% | ret={b_rl['mean_return']:+6.2f}")

        # --- Stage 2D: Behavioral Probes ---
        print("[4/5] Running counterfactual behavioral sensitivity probes...")
        probes = _run_counterfactual_probes(
            loaded_models.get("mirror_policy"),
            loaded_models.get("boss_dokkaebi_king"),
        )

        # --- Stage 3: Real Python <-> C++ Parity ---
        print(f"[5/5] Running Python(PyTorch) <-> C++ RLPolicyModel parity checks ({args.parity_samples} samples/model)...")
        parity_results = _run_cpp_parity_checks(proc, model_paths, collected_obs, num_samples=args.parity_samples)
        for pr in parity_results:
            print(
                f"      - {pr['model_file']:<40s} | max_diff={pr['max_abs_logit_diff']:.2e} "
                f"| argmax={pr['greedy_argmax_match_pct']:.1f}% | {pr['status']}"
            )

    elapsed = round(time.perf_counter() - t_start, 2)
    report_data: Dict[str, Any] = {
        "schema_version": "jangbaek_rl_eval_v1",
        "meta": {
            "generated_at": dt_mod.datetime.now().strftime("%Y-%m-%d %H:%M:%S"),
            "git_commit": _get_git_head_short(),
            "protocol": handshake.get("protocol", "jangbaek_rl_v1"),
            "mirror_obs_dim": int(handshake.get("mirror_obs_dim", 30)),
            "mirror_action_dim": int(handshake.get("mirror_action_dim", 8)),
            "boss_obs_dim": int(handshake.get("boss_obs_dim", 24)),
            "boss_action_dim": int(handshake.get("boss_action_dim", 8)),
            "episodes_per_benchmark": int(args.episodes),
            "parity_samples_per_model": int(args.parity_samples),
            "elapsed_sec": elapsed,
        },
        "verdict": "PASS",
        "checks": [],
        "recommendations": [],
        "cpp_parity": parity_results,
        "mindscape": {
            "progression": mindscape_progression,
            "head_to_head": mindscape_h2h,
        },
        "boss": {
            "matchups": boss_matchups,
        },
        "behavioral_probes": probes,
    }

    verdict, checks, recs = _build_checks_and_recommendations(report_data)
    report_data["verdict"] = verdict
    report_data["checks"] = checks
    report_data["recommendations"] = recs

    md_text = _render_dual_markdown(report_data)
    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_text(md_text, encoding="utf-8")

    print(f"\n=== [RL Eval Report] DONE ({elapsed:.2f}s) | Verdict: {verdict} | Saved -> {out_path.as_posix()} ===")
    parity_failed = any(p["status"] != "PASS" for p in parity_results)
    if parity_failed:
        return 2
    if args.strict and verdict == "FAIL":
        return 2
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
