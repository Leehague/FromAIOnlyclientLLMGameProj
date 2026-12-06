"""Interactive HTML5 Canvas RL Scenario Replay Studio Generator.

Records frame-by-frame spatial combat traces (`trace=True`) directly from
`JangbaekRPG.exe --rl-env` across Track A (Balance QA), Track B (In-Game Fun),
and Track C (MAP-Elites Discovered Skills), and bundles them into a single
zero-dependency interactive HTML5 replay viewer (`docs/code/rl_replay_viewer.html`).

Humans can double-click the generated HTML file in any browser to visually inspect:
  - Exact arena walls & pillars, agent/player movement trails, projectiles, AoE telegraphs, minions
  - Live 4-way wall clearance rays & projectile/zone threat sensors around the RL agent
  - Live 8-action probability distribution bars + valid-action masks + chosen action
  - Step-by-step reward, shaping delta, HP/MP/Energy/Shield, Play/Pause/Scrub/Speed controls

Usage:
    python tools/rl_env/replay_viewer.py --out docs/code/rl_replay_viewer.html
"""

from __future__ import annotations

import argparse
import datetime as dt_mod
import json
import sys
from pathlib import Path
from typing import Any, Dict, List, Optional

import torch

PROJECT_ROOT = Path(__file__).resolve().parents[2]
if str(PROJECT_ROOT) not in sys.path:
    sys.path.insert(0, str(PROJECT_ROOT))

from tools.rl_env.client import JangbaekRLProcess  # noqa: E402
from tools.rl_env.train_ppo import MaskedActorCritic, load_policy_from_json  # noqa: E402

MIRROR_ACTION_NAMES = [
    "IdleStrafe", "ChaseMelee", "MeleeSlash", "DashEvade",
    "CastSkill0", "CastSkill1", "CastSkill2", "RetreatKite",
]
BOSS_ACTION_NAMES = [
    "IdleReposition", "ChaseAStar", "MeleeSlam", "FireballRing",
    "AoeTelegraph", "ChargeDash", "SummonMinions", "EnrageRoar",
]


@torch.no_grad()
def record_scenario(
    proc: JangbaekRLProcess,
    *,
    scenario_id: str,
    title: str,
    track: str,
    arena: str,
    model: MaskedActorCritic,
    opponent_model: Optional[MaskedActorCritic] = None,
    player_mode: str = "heuristic_rush",
    reward_profile: str = "ingame_fun",
    skills: Optional[List[str]] = None,
    custom_skill_spec: Optional[Dict[str, Any]] = None,
    player_level: int = 5,
    seed: int = 101,
    max_steps: int = 260,
) -> Dict[str, Any]:
    if custom_skill_spec is not None:
        proc.register_skill(custom_skill_spec)

    use_skills = skills or ["whirlwind_slash", "ember_bolt", "aegis_heal"]
    p_mode = "external" if opponent_model is not None else player_mode
    resp = proc.reset(
        arena=arena,
        seed=seed,
        stage=3,
        player_level=player_level,
        skills=use_skills,
        ban_player_dosul=False,
        player_mode=p_mode,
        reward_profile=reward_profile,
        trace=True,
        dt=1.0 / 30.0,
        frame_skip=4,
        max_steps=max_steps,
    )
    arena_grid = resp.get("arena_grid", {"w": 24, "h": 20, "tile_size": 32, "solid": []})
    obs = list(resp["obs"])
    mask = list(resp["action_mask"])
    p_obs = list(resp["player_obs"])
    p_mask = list(resp["player_action_mask"])

    frames: List[Dict[str, Any]] = []
    cum_ret = 0.0
    winner = "none"

    for step_idx in range(max_steps):
        obs_t = torch.tensor(obs, dtype=torch.float32).unsqueeze(0)
        mask_t = torch.tensor(mask, dtype=torch.bool).unsqueeze(0)
        logits = model.actor_logits(obs_t).squeeze(0)
        safe_mask = mask_t.squeeze(0)
        if not safe_mask.any():
            safe_mask = torch.ones_like(safe_mask)
        masked_logits = logits.masked_fill(~safe_mask, -1e9)
        probs = torch.softmax(masked_logits, dim=-1).numpy().tolist()
        act = int(masked_logits.argmax().item())

        p_act: Optional[int] = None
        if opponent_model is not None:
            pa_t, _, _, _ = opponent_model.get_action_and_value(
                torch.tensor(p_obs, dtype=torch.float32).unsqueeze(0),
                torch.tensor(p_mask, dtype=torch.bool).unsqueeze(0),
                deterministic=False,
            )
            p_act = int(pa_t.item())

        resp = proc.step(act, player_action=p_act)
        r = float(resp["reward"])
        cum_ret += r
        tr = resp.get("trace", {})
        tr["step"] = step_idx + 1
        tr["reward"] = round(r, 3)
        tr["cum_ret"] = round(cum_ret, 2)
        tr["probs"] = [round(float(x), 3) for x in probs]
        tr["mask"] = [bool(b) for b in mask]
        frames.append(tr)

        if resp["terminated"] or resp["truncated"]:
            winner = str(resp["info"].get("winner", "draw"))
            break

        obs = list(resp["obs"])
        mask = list(resp["action_mask"])
        p_obs = list(resp["player_obs"])
        p_mask = list(resp["player_action_mask"])

    return {
        "id": scenario_id,
        "title": title,
        "track": track,
        "arena": arena,
        "skills": use_skills,
        "player_mode": p_mode,
        "reward_profile": reward_profile,
        "action_names": BOSS_ACTION_NAMES if arena == "boss" else MIRROR_ACTION_NAMES,
        "winner": winner,
        "total_steps": len(frames),
        "total_return": round(cum_ret, 2),
        "arena_grid": arena_grid,
        "frames": frames,
    }


HTML_TEMPLATE = r"""<!DOCTYPE html>
<html lang="ko">
<head>
<meta charset="UTF-8" />
<meta name="viewport" content="width=device-width, initial-scale=1.0" />
<title>장백비록 RL 전투 시나리오 비주얼 리플레이 뷰어</title>
<style>
  :root {
    --bg: #0f131b; --panel: #171d29; --border: #2c374c;
    --text: #e6edf7; --muted: #93a3bd; --gold: #f5c342;
    --cyan: #52e5c3; --red: #f25c54; --blue: #5da9ff;
  }
  * { box-sizing: border-box; }
  body {
    margin: 0; font-family: "Malgun Gothic", "Noto Sans KR", system-ui, sans-serif;
    background: var(--bg); color: var(--text); display: flex; flex-direction: column; height: 100vh;
  }
  header {
    padding: 10px 18px; background: var(--panel); border-bottom: 1px solid var(--border);
    display: flex; align-items: center; gap: 14px; flex-wrap: wrap;
  }
  header h1 { margin: 0; font-size: 16px; color: var(--gold); letter-spacing: 0.3px; }
  select, button {
    background: #20293a; color: var(--text); border: 1px solid var(--border);
    border-radius: 6px; padding: 6px 10px; font-size: 13px; cursor: pointer;
  }
  select:hover, button:hover { border-color: var(--cyan); }
  button.primary { background: #1e4240; border-color: var(--cyan); color: #d8fff6; font-weight: 600; }
  .badge {
    font-size: 12px; padding: 3px 8px; border-radius: 999px;
    background: #222c3f; border: 1px solid var(--border); color: var(--cyan);
  }
  main {
    flex: 1; display: grid; grid-template-columns: 1fr 350px; gap: 12px;
    padding: 12px; min-height: 0;
  }
  .stage-wrap {
    background: var(--panel); border: 1px solid var(--border); border-radius: 10px;
    display: flex; flex-direction: column; overflow: hidden;
  }
  .canvas-box {
    flex: 1; display: flex; align-items: center; justify-content: center;
    background: #0b0e14; position: relative; min-height: 0;
  }
  canvas { max-width: 100%; max-height: 100%; image-rendering: pixelated; border: 1px solid #242e40; }
  .controls {
    padding: 10px 14px; background: #141923; border-top: 1px solid var(--border);
    display: flex; align-items: center; gap: 10px; flex-wrap: wrap;
  }
  input[type=range] { flex: 1; min-width: 160px; accent-color: var(--cyan); }
  .side {
    background: var(--panel); border: 1px solid var(--border); border-radius: 10px;
    padding: 12px; overflow-y: auto; display: flex; flex-direction: column; gap: 12px;
  }
  .card {
    background: #121722; border: 1px solid var(--border); border-radius: 8px; padding: 10px;
  }
  .card h3 { margin: 0 0 8px; font-size: 13px; color: var(--gold); text-transform: uppercase; }
  .stat-row { display: flex; justify-content: space-between; font-size: 12.5px; margin-bottom: 4px; }
  .bar-bg { width: 100%; height: 9px; background: #232c3d; border-radius: 4px; overflow: hidden; margin-bottom: 6px; }
  .bar-fg { height: 100%; transition: width 0.05s linear; }
  .act-row { display: grid; grid-template-columns: 105px 1fr 46px; align-items: center; gap: 6px; font-size: 12px; margin-bottom: 5px; }
  .act-row.chosen { color: var(--gold); font-weight: 700; }
  .act-row.masked { color: #5f6c82; }
  .legend { display: flex; gap: 10px; flex-wrap: wrap; font-size: 11.5px; color: var(--muted); }
  .dot { display: inline-block; width: 9px; height: 9px; border-radius: 50%; margin-right: 4px; vertical-align: middle; }
</style>
</head>
<body>
<header>
  <h1>장백비록 RL 전투 시나리오 리플레이 뷰어</h1>
  <select id="scenarioSelect"></select>
  <span id="metaBadge" class="badge"></span>
  <span id="winnerBadge" class="badge"></span>
</header>

<main>
  <section class="stage-wrap">
    <div class="canvas-box">
      <canvas id="arenaCanvas" width="768" height="640"></canvas>
    </div>
    <div class="controls">
      <button id="playBtn" class="primary">▶ 재생</button>
      <button id="prevBtn">◀ 이전</button>
      <button id="nextBtn">다음 ▶</button>
      <select id="speedSel">
        <option value="0.25">0.25x</option>
        <option value="0.5">0.5x</option>
        <option value="1" selected>1.0x</option>
        <option value="2">2.0x</option>
        <option value="4">4.0x</option>
      </select>
      <input id="scrubber" type="range" min="0" max="1" value="0" />
      <span id="frameLabel" style="font-size:12.5px;min-width:85px;text-align:right;">0 / 0</span>
    </div>
  </section>

  <aside class="side">
    <div class="card">
      <h3>전투 상태 & 자원</h3>
      <div class="stat-row"><span style="color:var(--cyan)">RL 에이전트 HP</span><span id="agentHpTxt">-</span></div>
      <div class="bar-bg"><div id="agentHpBar" class="bar-fg" style="background:var(--cyan);width:100%"></div></div>
      <div class="stat-row"><span style="color:var(--red)">상대 플레이어 HP</span><span id="playerHpTxt">-</span></div>
      <div class="bar-bg"><div id="playerHpBar" class="bar-fg" style="background:var(--red);width:100%"></div></div>
      <div class="stat-row"><span>에이전트 자원</span><span id="agentResTxt">-</span></div>
      <div class="stat-row"><span>거리 / 투사체 위협</span><span id="sensorTxt">-</span></div>
      <div class="stat-row"><span>스텝 보상 / 누적 리턴</span><span id="rewardTxt">-</span></div>
    </div>

    <div class="card">
      <h3>실시간 정책 확률 (8종 액션 & 마스크)</h3>
      <div id="actionBars"></div>
    </div>

    <div class="card">
      <h3>시각 범례</h3>
      <div class="legend">
        <span><i class="dot" style="background:#52e5c3"></i>RL 에이전트 (궤적·4방 벽레이)</span>
        <span><i class="dot" style="background:#f25c54"></i>상대 플레이어</span>
        <span><i class="dot" style="background:#f5c342"></i>투사체</span>
        <span><i class="dot" style="background:#ff6b4a"></i>예고 장판</span>
        <span><i class="dot" style="background:#a78bfa"></i>소환수</span>
      </div>
      <p id="scenarioInfo" style="font-size:11.5px;color:var(--muted);margin:8px 0 0;line-height:1.45;"></p>
    </div>
  </aside>
</main>

<script>
const REPLAY_DATA = __REPLAY_JSON__;

const sel = document.getElementById("scenarioSelect");
const canvas = document.getElementById("arenaCanvas");
const ctx = canvas.getContext("2d");
const playBtn = document.getElementById("playBtn");
const prevBtn = document.getElementById("prevBtn");
const nextBtn = document.getElementById("nextBtn");
const speedSel = document.getElementById("speedSel");
const scrubber = document.getElementById("scrubber");
const frameLabel = document.getElementById("frameLabel");
const actionBarsEl = document.getElementById("actionBars");

let curScenario = REPLAY_DATA.scenarios[0];
let frameIdx = 0;
let playing = false;
let lastTs = 0;
let accumMs = 0;

REPLAY_DATA.scenarios.forEach((sc, i) => {
  const opt = document.createElement("option");
  opt.value = i;
  opt.textContent = `[${sc.track}] ${sc.title} (${sc.winner}, ${sc.total_steps}st)`;
  sel.appendChild(opt);
});

function loadScenario(idx) {
  curScenario = REPLAY_DATA.scenarios[idx];
  frameIdx = 0;
  playing = false;
  playBtn.textContent = "▶ 재생";
  scrubber.max = Math.max(0, curScenario.frames.length - 1);
  scrubber.value = 0;
  document.getElementById("metaBadge").textContent =
    `${curScenario.track} · ${curScenario.reward_profile} · ${curScenario.player_mode}`;
  document.getElementById("winnerBadge").textContent =
    `승자: ${curScenario.winner} (누적 ${curScenario.total_return >= 0 ? "+" : ""}${curScenario.total_return})`;
  document.getElementById("scenarioInfo").textContent =
    `스킬 구성: [${curScenario.skills.join(", ")}] | 단축키: Space(재생/정지), ←/→(1프레임 이동)`;
  const g = curScenario.arena_grid;
  canvas.width = (g.w || 24) * (g.tile_size || 32);
  canvas.height = (g.h || 20) * (g.tile_size || 32);
  renderFrame();
}

function renderFrame() {
  const g = curScenario.arena_grid;
  const ts = g.tile_size || 32;
  ctx.fillStyle = "#101520";
  ctx.fillRect(0, 0, canvas.width, canvas.height);

  // Arena walls & walkable floor grid
  for (let y = 0; y < g.h; y++) {
    for (let x = 0; x < g.w; x++) {
      const solid = g.solid[y] && g.solid[y][x] === 1;
      ctx.fillStyle = solid ? "#273145" : ((x + y) % 2 === 0 ? "#131a26" : "#151d2b");
      ctx.fillRect(x * ts, y * ts, ts, ts);
      if (solid) {
        ctx.strokeStyle = "#364561";
        ctx.strokeRect(x * ts + 0.5, y * ts + 0.5, ts - 1, ts - 1);
      }
    }
  }

  if (!curScenario.frames.length) return;
  const f = curScenario.frames[frameIdx];
  const ag = f.agent;
  const pl = f.player;

  // Movement trails (last 28 steps)
  const startTrail = Math.max(0, frameIdx - 28);
  const drawTrail = (getter, color) => {
    ctx.beginPath();
    for (let i = startTrail; i <= frameIdx; i++) {
      const pt = getter(curScenario.frames[i]);
      if (i === startTrail) ctx.moveTo(pt.x, pt.y);
      else ctx.lineTo(pt.x, pt.y);
    }
    ctx.strokeStyle = color;
    ctx.lineWidth = 2.2;
    ctx.stroke();
  };
  drawTrail(fr => fr.agent, "rgba(82,229,195,0.45)");
  drawTrail(fr => fr.player, "rgba(242,92,84,0.40)");

  // Telegraph AoE zones
  for (const tz of (f.telegraphs || [])) {
    ctx.beginPath();
    ctx.arc(tz.x, tz.y, tz.r, 0, Math.PI * 2);
    ctx.fillStyle = tz.fp ? "rgba(93,169,255,0.18)" : "rgba(255,107,74,0.20)";
    ctx.fill();
    ctx.strokeStyle = tz.fp ? "#5da9ff" : "#ff6b4a";
    ctx.lineWidth = 2;
    ctx.stroke();
    ctx.beginPath();
    ctx.arc(tz.x, tz.y, tz.r * tz.prog, 0, Math.PI * 2);
    ctx.fillStyle = tz.fp ? "rgba(93,169,255,0.28)" : "rgba(255,107,74,0.32)";
    ctx.fill();
  }

  // 4-Way wall sensor rays around RL agent
  const walls = f.walls || [1, 1, 1, 1];
  const dirs = [[0,-1],[0,1],[-1,0],[1,0]];
  dirs.forEach((d, i) => {
    const len = walls[i] * 128;
    ctx.beginPath();
    ctx.moveTo(ag.x, ag.y);
    ctx.lineTo(ag.x + d[0] * len, ag.y + d[1] * len);
    ctx.strokeStyle = walls[i] < 0.25 ? "rgba(255,90,85,0.75)" : "rgba(82,229,195,0.35)";
    ctx.lineWidth = 1.5;
    ctx.stroke();
  });

  // Minions
  for (const m of (f.minions || [])) {
    ctx.beginPath();
    ctx.arc(m.x, m.y, 9, 0, Math.PI * 2);
    ctx.fillStyle = "#a78bfa";
    ctx.fill();
  }

  // Projectiles
  for (const pr of (f.projectiles || [])) {
    ctx.beginPath();
    ctx.arc(pr.x, pr.y, 6, 0, Math.PI * 2);
    ctx.fillStyle = pr.fp ? "#60d5ff" : "#f5c342";
    ctx.fill();
    ctx.beginPath();
    ctx.moveTo(pr.x, pr.y);
    ctx.lineTo(pr.x - pr.vx * 0.05, pr.y - pr.vy * 0.05);
    ctx.strokeStyle = pr.fp ? "#60d5ff" : "#ff9b3d";
    ctx.lineWidth = 2;
    ctx.stroke();
  }

  // Player entity
  ctx.beginPath();
  ctx.arc(pl.x, pl.y, 13, 0, Math.PI * 2);
  ctx.fillStyle = "#f25c54";
  ctx.fill();
  ctx.strokeStyle = "#fff";
  ctx.lineWidth = 2;
  ctx.stroke();
  ctx.fillStyle = "#fff";
  ctx.font = "bold 11px sans-serif";
  ctx.textAlign = "center";
  ctx.fillText("P", pl.x, pl.y + 4);

  // RL Agent entity
  const agRad = curScenario.arena === "boss" ? 22 : 14;
  ctx.beginPath();
  ctx.arc(ag.x, ag.y, agRad, 0, Math.PI * 2);
  ctx.fillStyle = ag.enraged ? "#ff9f1c" : "#52e5c3";
  ctx.fill();
  ctx.strokeStyle = f.in_zone ? "#ff4d4f" : "#ffffff";
  ctx.lineWidth = f.in_zone ? 3 : 2;
  ctx.stroke();
  if (ag.shield > 0) {
    ctx.beginPath();
    ctx.arc(ag.x, ag.y, agRad + 5, 0, Math.PI * 2);
    ctx.strokeStyle = "#7dd3fc";
    ctx.lineWidth = 2;
    ctx.stroke();
  }
  ctx.fillStyle = "#0b1017";
  ctx.font = "bold 11px sans-serif";
  ctx.fillText(curScenario.arena === "boss" ? "BOSS" : "RL", ag.x, ag.y + 4);

  // Chosen action callout above agent
  const actName = curScenario.action_names[ag.action] || String(ag.action);
  ctx.fillStyle = "rgba(15,19,27,0.82)";
  ctx.fillRect(ag.x - 46, ag.y - agRad - 22, 92, 16);
  ctx.fillStyle = "#f5c342";
  ctx.font = "bold 11px sans-serif";
  ctx.fillText(actName, ag.x, ag.y - agRad - 10);

  // Update side HUD
  scrubber.value = frameIdx;
  frameLabel.textContent = `${frameIdx + 1} / ${curScenario.frames.length}`;
  document.getElementById("agentHpTxt").textContent = `${ag.hp} / ${ag.max_hp}`;
  document.getElementById("agentHpBar").style.width = `${Math.max(0, 100 * ag.hp / Math.max(1, ag.max_hp))}%`;
  document.getElementById("playerHpTxt").textContent = `${pl.hp} / ${pl.max_hp}`;
  document.getElementById("playerHpBar").style.width = `${Math.max(0, 100 * pl.hp / Math.max(1, pl.max_hp))}%`;
  document.getElementById("agentResTxt").textContent =
    curScenario.arena === "boss"
      ? (ag.enraged ? "광폭화 (Phase 2)" : "일반 (Phase 1)")
      : `MP ${ag.mp} | 기력 ${ag.en} | 보호막 ${ag.shield}`;
  const dist = Math.hypot(pl.x - ag.x, pl.y - ag.y);
  document.getElementById("sensorTxt").textContent =
    `${dist.toFixed(0)}px | 투사체 ${(f.proj_prox * 100).toFixed(0)}%${f.in_zone ? " | 장판위험!" : ""}`;
  document.getElementById("rewardTxt").textContent =
    `${f.reward >= 0 ? "+" : ""}${f.reward.toFixed(3)} (shaping ${f.shaping >= 0 ? "+" : ""}${(f.shaping || 0).toFixed(2)}) | 누적 ${f.cum_ret >= 0 ? "+" : ""}${f.cum_ret.toFixed(2)}`;

  // Action probability bars
  actionBarsEl.innerHTML = "";
  curScenario.action_names.forEach((name, i) => {
    const valid = f.mask[i];
    const prob = f.probs[i] || 0;
    const chosen = (i === ag.action);
    const row = document.createElement("div");
    row.className = "act-row" + (chosen ? " chosen" : (!valid ? " masked" : ""));
    row.innerHTML = `
      <span>${name}</span>
      <div class="bar-bg" style="margin:0"><div class="bar-fg" style="width:${(prob*100).toFixed(1)}%;background:${chosen ? "#f5c342" : "#5da9ff"}"></div></div>
      <span style="text-align:right">${valid ? (prob*100).toFixed(1)+"%" : "MASK"}</span>
    `;
    actionBarsEl.appendChild(row);
  });
}

function tick(ts) {
  if (playing) {
    if (!lastTs) lastTs = ts;
    const dt = ts - lastTs;
    lastTs = ts;
    const stepMs = 133 / parseFloat(speedSel.value);
    accumMs += dt;
    while (accumMs >= stepMs) {
      accumMs -= stepMs;
      if (frameIdx + 1 < curScenario.frames.length) {
        frameIdx++;
      } else {
        playing = false;
        playBtn.textContent = "▶ 재생";
        break;
      }
    }
    renderFrame();
  } else {
    lastTs = 0;
  }
  requestAnimationFrame(tick);
}

sel.addEventListener("change", () => loadScenario(parseInt(sel.value, 10)));
playBtn.addEventListener("click", () => {
  if (frameIdx >= curScenario.frames.length - 1) frameIdx = 0;
  playing = !playing;
  playBtn.textContent = playing ? "⏸ 일시정지" : "▶ 재생";
});
prevBtn.addEventListener("click", () => { playing = false; playBtn.textContent = "▶ 재생"; frameIdx = Math.max(0, frameIdx - 1); renderFrame(); });
nextBtn.addEventListener("click", () => { playing = false; playBtn.textContent = "▶ 재생"; frameIdx = Math.min(curScenario.frames.length - 1, frameIdx + 1); renderFrame(); });
scrubber.addEventListener("input", () => { playing = false; playBtn.textContent = "▶ 재생"; frameIdx = parseInt(scrubber.value, 10); renderFrame(); });
window.addEventListener("keydown", (e) => {
  if (e.code === "Space") { e.preventDefault(); playBtn.click(); }
  else if (e.code === "ArrowLeft") { prevBtn.click(); }
  else if (e.code === "ArrowRight") { nextBtn.click(); }
});

loadScenario(0);
requestAnimationFrame(tick);
</script>
</body>
</html>
"""


def main() -> int:
    parser = argparse.ArgumentParser(description="Generate Interactive HTML5 RL Combat Scenario Replay Viewer")
    parser.add_argument("--out", type=str, default="docs/code/rl_replay_viewer.html")
    parser.add_argument("--qa-dir", type=str, default="experiments/balance_qa")
    parser.add_argument("--prod-dir", type=str, default="data/rl_models")
    parser.add_argument("--discovered-skills", type=str, default="experiments/discovered_skills.json")
    args = parser.parse_args()

    qa_dir = PROJECT_ROOT / args.qa_dir
    prod_dir = PROJECT_ROOT / args.prod_dir
    disc_path = PROJECT_ROOT / args.discovered_skills
    out_path = Path(args.out)
    if not out_path.is_absolute():
        out_path = PROJECT_ROOT / out_path

    scenarios: List[Dict[str, Any]] = []
    with JangbaekRLProcess() as proc:
        # 1. Track B (In-Game Fun) Mindscape & Boss scenarios
        prod_mirror = load_policy_from_json(prod_dir / "mirror_policy.json") if (prod_dir / "mirror_policy.json").exists() else None
        prod_boss = load_policy_from_json(prod_dir / "boss_dokkaebi_king.json") if (prod_dir / "boss_dokkaebi_king.json").exists() else None

        if prod_mirror is not None:
            scenarios.append(record_scenario(
                proc, scenario_id="track_b_mirror_rush", title="심상 거울 자아 vs 돌격형 플레이어",
                track="Track B · 인게임", arena="mindscape", model=prod_mirror,
                player_mode="heuristic_rush", reward_profile="ingame_fun", player_level=6, seed=201,
            ))
            scenarios.append(record_scenario(
                proc, scenario_id="track_b_mirror_kite", title="심상 거울 자아 vs 카이팅 플레이어",
                track="Track B · 인게임", arena="mindscape", model=prod_mirror,
                player_mode="heuristic_kite", reward_profile="ingame_fun", player_level=6, seed=202,
            ))
            scenarios.append(record_scenario(
                proc, scenario_id="track_b_mirror_selfplay", title="심상 거울 자아 Self-Play (챔피언 vs 챔피언)",
                track="Track B · 인게임", arena="mindscape", model=prod_mirror, opponent_model=prod_mirror,
                reward_profile="ingame_fun", player_level=6, seed=203,
            ))

        if prod_boss is not None:
            scenarios.append(record_scenario(
                proc, scenario_id="track_b_boss_rush", title="대도깨비 왕 쇠뿔 vs Lv4 돌격형 플레이어",
                track="Track B · 인게임", arena="boss", model=prod_boss,
                player_mode="heuristic_rush", reward_profile="ingame_fun", player_level=4, seed=301,
            ))
            if prod_mirror is not None:
                scenarios.append(record_scenario(
                    proc, scenario_id="track_b_boss_rl", title="대도깨비 왕 쇠뿔 vs Lv4 RL 플레이어",
                    track="Track B · 인게임", arena="boss", model=prod_boss, opponent_model=prod_mirror,
                    reward_profile="ingame_fun", player_level=4, seed=302,
                ))

        # 2. Track A (Balance QA) comparison scenarios if available
        qa_mirror = load_policy_from_json(qa_dir / "mirror_policy.json") if (qa_dir / "mirror_policy.json").exists() else None
        qa_boss = load_policy_from_json(qa_dir / "boss_dokkaebi_king.json") if (qa_dir / "boss_dokkaebi_king.json").exists() else None
        if qa_mirror is not None:
            scenarios.append(record_scenario(
                proc, scenario_id="track_a_qa_mirror", title="밸런스 QA(무편향) 심상 거울 자아 vs 돌격형",
                track="Track A · 밸런스QA", arena="mindscape", model=qa_mirror,
                player_mode="heuristic_rush", reward_profile="balance_qa", player_level=6, seed=201,
            ))
        if qa_boss is not None:
            scenarios.append(record_scenario(
                proc, scenario_id="track_a_qa_boss", title="밸런스 QA(무편향) 대도깨비 왕 vs Lv4 돌격형",
                track="Track A · 밸런스QA", arena="boss", model=qa_boss,
                player_mode="heuristic_rush", reward_profile="balance_qa", player_level=4, seed=301,
            ))

        # 3. Track C (Discovered Skills) showcase
        if prod_mirror is not None and disc_path.exists():
            disc_list = json.loads(disc_path.read_text(encoding="utf-8"))
            for i, sk in enumerate(disc_list[:2], 1):
                scenarios.append(record_scenario(
                    proc, scenario_id=f"track_c_skill_{i}",
                    title=f"신규 탐색 스킬 #{i}: {sk['id']}",
                    track="Track C · 스킬탐색", arena="mindscape", model=prod_mirror,
                    player_mode="heuristic_rush" if i == 1 else "heuristic_kite",
                    reward_profile="balance_qa",
                    skills=[sk["id"], "ember_bolt", "aegis_heal"],
                    custom_skill_spec=sk, player_level=6, seed=400 + i,
                ))

    payload = {
        "generated_at": dt_mod.datetime.now().strftime("%Y-%m-%d %H:%M:%S"),
        "scenarios": scenarios,
    }
    html = HTML_TEMPLATE.replace("__REPLAY_JSON__", json.dumps(payload, ensure_ascii=False))
    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_text(html, encoding="utf-8")
    print(f"=== [Replay Viewer] Recorded {len(scenarios)} visual scenarios -> {out_path.as_posix()} ({len(html)//1024} KB) ===")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
