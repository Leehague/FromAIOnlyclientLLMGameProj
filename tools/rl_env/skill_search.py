"""Track C: MAP-Elites + RL Playtesting Procedural Skill Discovery Engine.

Explores finite grammar-constrained combinations of the engine's atomic effects
(`damage_aoe`, `dash_impulse`, `spawn_projectile`+`on_hit`, `spawn_zone`+`on_explode`,
`stun`, `heal`, `shield`, `buff_stat`, `restore_resource`) under a strict Power Budget,
dynamically injects each candidate into `JangbaekRPG.exe --rl-env` via `register_skill`,
and evaluates them with real C++ combat physics against Rush & Kite opponents.

Populates a 3x3 MAP-Elites Quality-Diversity archive:
  - Row (Engagement Distance): Close (<95px) | Mid (95..145px) | Long (>145px)
  - Col (Combat Tempo/Style):  Burst (<115 steps) | Balanced (115..175 steps) | Control (>175 steps)

Generates a dual-audience Markdown + embedded JSON report (`docs/code/rl_skill_discovery_report.md`)
and saves top candidate skill JSON specs (`experiments/discovered_skills.json`) for replay/adoption.

Usage:
    python tools/rl_env/skill_search.py --candidates 36 --episodes 10
"""

from __future__ import annotations

import argparse
import datetime as dt_mod
import json
import math
import random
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
from tools.rl_env.train_ppo import MaskedActorCritic, load_policy_from_json  # noqa: E402

DELIVERY_BINS = [("근접/범위 (Melee AoE)",), ("돌진/기동 (Dash Strike)",), ("원거리/장판 (Ranged & Zone)",)]
ROLE_BINS = [("순수 화력 (Offense)",), ("군중제어/견제 (CC & Tempo)",), ("생존/버프 (Sustain & Buff)",)]


def _archetype_bins(delivery: str, secondary: str) -> Tuple[int, int]:
    d_idx = 0 if delivery == "melee_aoe" else (1 if delivery == "dash_strike" else 2)
    r_idx = 0 if secondary == "none" else (1 if secondary in ("stun", "buff_speed") else 2)
    return d_idx, r_idx


def generate_candidate_skill(idx: int, rng: random.Random) -> Tuple[Dict[str, Any], Dict[str, Any]]:
    """Grammar-constrained atomic skill generator with balanced Power Budget."""
    deliveries = ["melee_aoe", "dash_strike", "projectile_single", "projectile_fan", "telegraph_zone"]
    secondaries = ["none", "stun", "shield", "heal", "buff_atk", "buff_speed", "restore_resource"]
    tiers = [
        {"label": "Light", "dmg_scale": 0.85, "cd_scale": 0.78, "cost_scale": 0.80},
        {"label": "Standard", "dmg_scale": 1.00, "cd_scale": 1.00, "cost_scale": 1.00},
        {"label": "Heavy", "dmg_scale": 1.25, "cd_scale": 1.32, "cost_scale": 1.25},
    ]

    delivery = deliveries[idx % len(deliveries)] if idx < 15 else rng.choice(deliveries)
    secondary = secondaries[(idx // len(deliveries)) % len(secondaries)] if idx < 35 else rng.choice(secondaries)
    tier = tiers[idx % len(tiers)] if idx < 21 else rng.choice(tiers)

    is_dosul = delivery in ("projectile_single", "projectile_fan", "telegraph_zone") or secondary in ("shield", "heal")
    school = "dosul" if is_dosul else "martial"
    cost_type = "energy" if is_dosul else "mp"

    effects: List[Dict[str, Any]] = []
    power_budget = 0.0

    # --- Delivery Core ---
    if delivery == "melee_aoe":
        rad = round(rng.choice([68.0, 82.0, 96.0]), 1)
        mult = round(1.65 * tier["dmg_scale"], 2)
        effects.append({"type": "vfx", "art_id": 602, "scale": 3.2, "duration": 0.30, "tint": [255, 220, 120, 230]})
        effects.append({"type": "damage_aoe", "target": "caster_aoe", "radius": rad, "atk_multiplier": mult, "knockback": 210.0})
        power_budget += mult * 12.0 + (rad - 60.0) * 0.12
    elif delivery == "dash_strike":
        dist = round(rng.choice([78.0, 105.0, 130.0]), 1)
        mult = round(1.45 * tier["dmg_scale"], 2)
        effects.append({"type": "dash_impulse", "target": "self", "speed": 420.0, "duration": round(dist / 420.0, 2)})
        effects.append({"type": "damage_aoe", "target": "caster_aoe", "radius": 72.0, "atk_multiplier": mult, "knockback": 180.0})
        power_budget += mult * 11.5 + 8.0
    elif delivery == "projectile_single":
        spd = round(rng.choice([210.0, 265.0, 320.0]), 1)
        mult = round(1.55 * tier["dmg_scale"], 2)
        on_hit: List[Dict[str, Any]] = []
        if secondary == "stun":
            on_hit.append({"type": "stun", "duration": round(0.9 * tier["dmg_scale"], 2)})
            power_budget += 8.0
        effects.append({
            "type": "spawn_projectile", "target": "facing", "count": 1, "spread_deg": 0.0,
            "speed": spd, "atk_multiplier": mult, "art_id": 603, "on_hit": on_hit,
        })
        power_budget += mult * 12.5 + (spd - 180.0) * 0.03
    elif delivery == "projectile_fan":
        cnt = rng.choice([3, 5])
        spd = round(rng.choice([190.0, 235.0]), 1)
        mult = round((0.88 if cnt == 3 else 0.65) * tier["dmg_scale"], 2)
        effects.append({
            "type": "spawn_projectile", "target": "facing", "count": cnt, "spread_deg": 34.0 if cnt == 3 else 52.0,
            "speed": spd, "atk_multiplier": mult, "art_id": 603, "on_hit": [],
        })
        power_budget += mult * cnt * 7.2
    else:  # telegraph_zone
        rad = round(rng.choice([54.0, 68.0]), 1)
        delay = round(rng.choice([0.65, 0.85]), 2)
        mult = round(1.85 * tier["dmg_scale"], 2)
        on_exp: List[Dict[str, Any]] = []
        if secondary == "stun":
            on_exp.append({"type": "stun", "duration": 1.0})
            power_budget += 7.0
        effects.append({
            "type": "spawn_zone", "target": "target_pos", "radius": rad,
            "duration": delay, "atk_multiplier": mult, "on_explode": on_exp,
        })
        power_budget += mult * 11.5 + (rad - 48.0) * 0.15

    # --- Secondary Utility Payload ---
    if secondary == "stun" and delivery not in ("projectile_single", "telegraph_zone"):
        effects.append({"type": "stun", "target": "caster_aoe", "radius": 84.0, "duration": round(0.95 * tier["dmg_scale"], 2)})
        power_budget += 8.5
    elif secondary == "shield":
        sh_amt = int(round(42 * tier["dmg_scale"]))
        effects.append({"type": "shield", "target": "self", "flat_amount": sh_amt, "duration": 4.5})
        power_budget += sh_amt * 0.18
    elif secondary == "heal":
        h_amt = int(round(24 * tier["dmg_scale"]))
        effects.append({"type": "heal", "target": "self", "flat_amount": h_amt, "max_hp_ratio": 0.08})
        power_budget += h_amt * 0.35
    elif secondary == "buff_atk":
        effects.append({"type": "buff_stat", "target": "self", "stat": "atk", "multiplier": 1.25, "duration": 4.5})
        power_budget += 7.5
    elif secondary == "buff_speed":
        effects.append({"type": "buff_stat", "target": "self", "stat": "speed", "multiplier": 1.28, "duration": 3.5})
        power_budget += 6.5
    elif secondary == "restore_resource":
        effects.append({"type": "restore_resource", "target": "self", "cost_type": "mp" if is_dosul else "energy", "flat_amount": 20})
        power_budget += 5.5

    # Enforce strict Power Budget -> cost & cooldown scale linearly with power_budget
    cost_amount = int(round(max(12.0, min(42.0, 8.0 + power_budget * 0.65 * tier["cost_scale"]))))
    cooldown = round(max(2.2, min(9.0, 1.6 + power_budget * 0.125 * tier["cd_scale"])), 2)

    skill_id = f"gen_sk_{idx:02d}_{delivery[:4]}_{secondary[:4]}"
    glyph_map = {
        "melee_aoe": "斬", "dash_strike": "疾", "projectile_single": "火",
        "projectile_fan": "星", "telegraph_zone": "雷",
    }
    spec: Dict[str, Any] = {
        "id": skill_id,
        "name": f"[탐색안#{idx:02d}] {delivery}+{secondary} ({tier['label']})",
        "school": school,
        "kind": "active",
        "passive_trigger": "none",
        "description": f"MAP-Elites 자동 생성 후보 ({delivery} + {secondary}, 예산 {power_budget:.1f})",
        "icon_art_id": 603 if is_dosul else 602,
        "cost_type": cost_type,
        "cost_amount": cost_amount,
        "cooldown": cooldown,
        "unlock_level": 1,
        "cast_glyph": glyph_map.get(delivery, "氣") if is_dosul else "",
        "effects": effects,
    }
    meta = {
        "delivery": delivery,
        "secondary": secondary,
        "tier": tier["label"],
        "power_budget": round(power_budget, 2),
        "school": school,
        "cost": f"{cost_amount} {cost_type.upper()}",
        "cooldown": cooldown,
    }
    return spec, meta


@torch.no_grad()
def evaluate_candidate_skill(
    proc: JangbaekRLProcess,
    skill_spec: Dict[str, Any],
    playtester: Optional[MaskedActorCritic],
    episodes: int,
    seed_base: int,
) -> Dict[str, Any]:
    """Injects skill_spec into C++ engine and evaluates it against Rush + Kite opponents."""
    proc.register_skill(skill_spec)
    skill_id = skill_spec["id"]
    loadout = [skill_id, "ember_bolt", "aegis_heal"]

    wins = 0
    losses = 0
    draws = 0
    dists: List[float] = []
    lengths: List[int] = []
    returns: List[float] = []
    slot0_casts = 0
    total_steps = 0

    for ep in range(episodes):
        p_mode = "heuristic_kite" if (ep % 2 == 1) else "heuristic_rush"
        resp = proc.reset(
            arena="mindscape",
            seed=seed_base + ep,
            stage=3,
            player_level=6,
            skills=loadout,
            ban_player_dosul=False,
            player_mode=p_mode,
            reward_profile="balance_qa",
            dt=1.0 / 30.0,
            frame_skip=4,
            max_steps=300,
        )
        obs = list(resp["obs"])
        mask = list(resp["action_mask"])
        ep_ret = 0.0
        ep_len = 0
        while True:
            if playtester is not None:
                act_t, _, _, _ = playtester.get_action_and_value(
                    torch.tensor(obs, dtype=torch.float32).unsqueeze(0),
                    torch.tensor(mask, dtype=torch.bool).unsqueeze(0),
                    deterministic=True,
                )
                act = int(act_t.item())
            else:
                # Smart fallback: cast Slot0 when ready, else melee/chase
                act = 4 if mask[4] else (2 if (obs[7] * 320.0 < 52.0 and mask[2]) else 1)

            if act == 4:
                slot0_casts += 1
            total_steps += 1
            dists.append(float(obs[7]) * 320.0)

            resp = proc.step(act)
            ep_ret += float(resp["reward"])
            ep_len += 1
            if resp["terminated"] or resp["truncated"]:
                w = resp["info"].get("winner", "draw")
                if w == "agent":
                    wins += 1
                elif w == "player":
                    losses += 1
                else:
                    draws += 1
                break
            obs = list(resp["obs"])
            mask = list(resp["action_mask"])

        returns.append(ep_ret)
        lengths.append(ep_len)

    win_rate = 100.0 * (wins + 0.5 * draws) / max(1, episodes)
    avg_dist = float(np.mean(dists)) if dists else 120.0
    avg_steps = float(np.mean(lengths)) if lengths else 150.0
    casts_per_ep = slot0_casts / max(1, episodes)

    # Multi-objective Quality-Diversity Fitness (NOT "OP=best", targets balanced fun sweet spot!)
    # 1. Balance Sweet Spot: peaks at 52% win rate, penalizes OP (>75%) or useless (<25%)
    balance_score = max(0.0, 1.0 - abs(win_rate - 52.0) / 48.0)
    # 2. Usage Viability: reward skills that RL actually casts ~2..8 times per fight
    usage_score = min(1.0, casts_per_ep / 3.5) if casts_per_ep <= 10.0 else max(0.3, 1.0 - (casts_per_ep - 10.0) * 0.08)
    # 3. Decisiveness: penalize timeout stalemates
    decisive_score = 1.0 - (draws / max(1, episodes))
    fitness = round(0.55 * balance_score + 0.25 * usage_score + 0.20 * decisive_score, 4)

    return {
        "episodes": episodes,
        "wins": wins,
        "losses": losses,
        "draws": draws,
        "win_rate_pct": round(win_rate, 1),
        "mean_return": round(float(np.mean(returns)), 2),
        "avg_dist_px": round(avg_dist, 1),
        "avg_steps": round(avg_steps, 1),
        "casts_per_ep": round(casts_per_ep, 2),
        "fitness": fitness,
    }


def render_skill_discovery_markdown(report: Dict[str, Any]) -> str:
    meta = report["meta"]
    archive = report["map_elites_archive"]
    top_skills = report["top_discovered_skills"]

    lines: List[str] = []
    lines.append("# 장백비록 Track C: MAP-Elites + RL Playtesting 신규 스킬 탐색 리포트")
    lines.append("")
    lines.append(
        f"> **생성 시각**: `{meta['generated_at']}` | **탐색 후보**: `{meta['candidates_evaluated']}종` | "
        f"**채워진 행동 격자**: `{meta['filled_cells']}/9칸` | **플레이테스터**: `{meta['playtester_model']}`"
    )
    lines.append("")
    lines.append(
        "기존 캐릭터·몬스터 스펙을 고정한 상태에서 **원자 효과 문법 + 파워 예산 규칙**으로 조합한 후보 스킬들을 "
        "`JangbaekRPG.exe --rl-env`의 `register_skill`로 동적 주입하고, 실제 C++ 전투 물리로 평가한 결과입니다. "
        "단순 최강(OP)이 아니라 **적정 승률(52% 근방) · 실사용 빈도 · 결판성 · 행동 차별성**이 높은 조합을 선발합니다."
    )
    lines.append("")

    # 3x3 MAP-Elites Behavioral Niche Grid
    lines.append("## 1. 3×3 MAP-Elites 스킬 니치 격자 (전달 계열 × 전술 역할)")
    lines.append("")
    header = "| 전달 계열 \\ 전술 역할 | " + " | ".join(b[0] for b in ROLE_BINS) + " |"
    sep = "| :--- | " + " | ".join(":---:" for _ in ROLE_BINS) + " |"
    lines.append(header)
    lines.append(sep)
    for r_idx, (r_label,) in enumerate(DELIVERY_BINS):
        cells: List[str] = []
        for c_idx in range(len(ROLE_BINS)):
            key = f"{r_idx}_{c_idx}"
            entry = archive.get(key)
            if entry:
                m = entry["meta"]
                ev = entry["eval"]
                cells.append(
                    f"**`{m['delivery']}+{m['secondary']}`**<br>"
                    f"적합도 `{ev['fitness']:.2f}` · 승률 `{ev['win_rate_pct']:.0f}%`<br>"
                    f"`{m['cost']}` / `{m['cooldown']}s`"
                )
            else:
                cells.append("*(미발굴)*")
        lines.append(f"| **{r_label}** | " + " | ".join(cells) + " |")
    lines.append("")

    # Top Discovered Skills Table
    lines.append("## 2. 상위 유망 신규 스킬 후보 (채택 검토용)")
    lines.append("")
    lines.append("| 순위 | 후보 ID | 전달 방식 + 보조 효과 | 계열 | 코스트 / 쿨 | 승률 | 평균 거리 | 평균 스텝 | 시전/판 | 종합 적합도 |")
    lines.append("| :---: | :--- | :--- | :---: | :---: | :---: | :---: | :---: | :---: | :---: |")
    for rank, item in enumerate(top_skills, 1):
        m = item["meta"]
        ev = item["eval"]
        lines.append(
            f"| {rank} | `{item['spec']['id']}` | `{m['delivery']} + {m['secondary']}` ({m['tier']}) | `{m['school']}` | "
            f"`{m['cost']}` / `{m['cooldown']}s` | **{ev['win_rate_pct']:.1f}%** | `{ev['avg_dist_px']:.0f}px` | "
            f"`{ev['avg_steps']:.0f}` | `{ev['casts_per_ep']:.1f}회` | **`{ev['fitness']:.3f}`** |"
        )
    lines.append("")

    # Copy-pasteable top 3 JSON specs
    lines.append("## 3. 최상위 3종 스킬 파이프라인 JSON (기획 브랜딩 후 `data/skills.json` 편입 가능)")
    lines.append("")
    for rank, item in enumerate(top_skills[:3], 1):
        lines.append(f"### 후보 #{rank}: `{item['spec']['id']}` (적합도 `{item['eval']['fitness']:.3f}`, 승률 `{item['eval']['win_rate_pct']:.1f}%`)")
        lines.append("```json")
        lines.append(json.dumps(item["spec"], ensure_ascii=False, indent=2))
        lines.append("```")
        lines.append("")

    lines.append("---")
    lines.append("")
    lines.append("<details>")
    lines.append("<summary>🤖 LLM / 자동화용 정규 JSON 데이터 (jangbaek_skill_discovery_v1)</summary>")
    lines.append("")
    lines.append("<!-- RL_SKILL_DISCOVERY_JSON_BEGIN -->")
    lines.append("```json")
    lines.append(json.dumps(report, ensure_ascii=False, indent=2))
    lines.append("```")
    lines.append("<!-- RL_SKILL_DISCOVERY_JSON_END -->")
    lines.append("")
    lines.append("</details>")
    lines.append("")
    return "\n".join(lines)


def main() -> int:
    parser = argparse.ArgumentParser(description="Track C: MAP-Elites + RL Playtesting Procedural Skill Discovery")
    parser.add_argument("--candidates", type=int, default=35, help="Number of candidate skill combinations to evaluate")
    parser.add_argument("--episodes", type=int, default=10, help="Evaluation episodes per candidate (split Rush/Kite)")
    parser.add_argument("--model", type=str, default="data/rl_models/mirror_policy.json", help="RL playtester policy JSON")
    parser.add_argument("--out", type=str, default="docs/code/rl_skill_discovery_report.md")
    parser.add_argument("--save-json", type=str, default="experiments/discovered_skills.json")
    parser.add_argument("--seed", type=int, default=2026)
    args = parser.parse_args()

    rng = random.Random(args.seed)
    model_path = Path(args.model)
    if not model_path.is_absolute():
        model_path = PROJECT_ROOT / model_path
    playtester = load_policy_from_json(model_path) if model_path.exists() else None

    out_path = Path(args.out)
    if not out_path.is_absolute():
        out_path = PROJECT_ROOT / out_path
    save_json_path = Path(args.save_json)
    if not save_json_path.is_absolute():
        save_json_path = PROJECT_ROOT / save_json_path

    t0 = time.perf_counter()
    print(f"=== [Track C: MAP-Elites Skill Discovery] Evaluating {args.candidates} atomic combinations ({args.episodes} eps each) ===")

    archive: Dict[str, Dict[str, Any]] = {}
    all_entries: List[Dict[str, Any]] = []

    with JangbaekRLProcess() as proc:
        for i in range(args.candidates):
            spec, meta = generate_candidate_skill(i, rng)
            ev = evaluate_candidate_skill(proc, spec, playtester, episodes=args.episodes, seed_base=6000)
            entry = {"spec": spec, "meta": meta, "eval": ev}
            all_entries.append(entry)

            d_bin, r_bin = _archetype_bins(meta["delivery"], meta["secondary"])
            ev["delivery_bin"] = d_bin
            ev["role_bin"] = r_bin
            cell_key = f"{d_bin}_{r_bin}"
            if cell_key not in archive or ev["fitness"] > archive[cell_key]["eval"]["fitness"]:
                archive[cell_key] = entry

            if (i + 1) % 5 == 0 or (i + 1) == args.candidates:
                print(
                    f"  [{i + 1:2d}/{args.candidates}] {spec['id']:<28s} | win={ev['win_rate_pct']:5.1f}% "
                    f"| dist={ev['avg_dist_px']:5.1f}px | st={ev['avg_steps']:5.1f} | fit={ev['fitness']:.3f} | cells={len(archive)}/9"
                )

    top_skills = sorted(archive.values(), key=lambda x: x["eval"]["fitness"], reverse=True)
    elapsed = round(time.perf_counter() - t0, 2)

    report = {
        "schema_version": "jangbaek_skill_discovery_v1",
        "meta": {
            "generated_at": dt_mod.datetime.now().strftime("%Y-%m-%d %H:%M:%S"),
            "candidates_evaluated": args.candidates,
            "episodes_per_candidate": args.episodes,
            "filled_cells": len(archive),
            "playtester_model": model_path.relative_to(PROJECT_ROOT).as_posix() if playtester else "heuristic",
            "elapsed_sec": elapsed,
        },
        "map_elites_archive": archive,
        "top_discovered_skills": top_skills,
    }

    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_text(render_skill_discovery_markdown(report), encoding="utf-8")

    save_json_path.parent.mkdir(parents=True, exist_ok=True)
    save_json_path.write_text(
        json.dumps([x["spec"] for x in top_skills], ensure_ascii=False, indent=2),
        encoding="utf-8",
    )

    print(f"=== [Track C] DONE ({elapsed:.2f}s) | {len(archive)}/9 MAP-Elites cells filled | Saved -> {out_path.as_posix()} ===")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
