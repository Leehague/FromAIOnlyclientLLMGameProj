"""Verification & throughput benchmark for the Headless C++ <-> Python RL Bridge."""

from __future__ import annotations

import argparse
import random
import sys
import time
from pathlib import Path
from typing import List

ROOT = Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from tools.rl_env import JangbaekArenaEnv, JangbaekRLProcess  # noqa: E402


def pick_valid_action(rng: random.Random, mask: List[bool]) -> int:
    valid = [i for i, ok in enumerate(mask) if ok]
    return rng.choice(valid) if valid else 0


def run_benchmark(episodes: int = 8, frame_skip: int = 4) -> None:
    print("=== [RL-Bridge] Stage 1 Headless Simulation Verification & Benchmark ===")

    # 1. Protocol Ping & Determinism Check
    with JangbaekRLProcess() as proc:
        meta = proc.ping()
        assert meta["protocol"] == "jangbaek_rl_v1", f"Unexpected protocol: {meta}"
        print(
            f"[OK] Handshake: protocol={meta['protocol']} "
            f"mirror=({meta['mirror_obs_dim']}d -> {meta['mirror_action_dim']}a) "
            f"boss=({meta['boss_obs_dim']}d -> {meta['boss_action_dim']}a)"
        )

        # Deterministic replay test (same seed + same actions => identical trajectories)
        traces = []
        for _ in range(2):
            r0 = proc.reset(arena="mindscape", seed=12345, stage=1, frame_skip=frame_skip, max_steps=60)
            seq = [r0["obs"]]
            for act in [1, 1, 2, 4, 3, 1, 2, 5, 0, 7]:
                st = proc.step(act, player_action=1)
                seq.append(st["obs"])
                if st["terminated"] or st["truncated"]:
                    break
            traces.append(seq)
        assert traces[0] == traces[1], "Determinism check failed for identical seed & actions!"
        print(f"[OK] Deterministic seeding verified ({len(traces[0]) - 1} steps identical)")

    # 2. Mindscape Self-Play & Heuristic Arena Throughput Benchmark
    rng = random.Random(77)
    total_steps = 0
    winners = {"agent": 0, "player": 0, "draw": 0, "none": 0}

    t0 = time.perf_counter()
    with JangbaekArenaEnv(arena="mindscape", stage=2, player_level=6, frame_skip=frame_skip, max_steps=300) as env:
        # Half episodes vs built-in heuristic, half episodes Self-Play (2 external policies)
        for ep in range(episodes):
            if ep >= episodes // 2:
                env.set_opponent_policy(lambda _obs, pmask: pick_valid_action(rng, pmask))
            else:
                env.set_opponent_policy(None)

            obs, info = env.reset(seed=100 + ep)
            assert len(obs) == env.obs_dim
            done = False
            while not done:
                mask = list(env.action_masks())
                act = pick_valid_action(rng, mask)
                obs, reward, terminated, truncated, info = env.step(act)
                total_steps += 1
                done = terminated or truncated
            w = info.get("winner", "none")
            winners[w] = winners.get(w, 0) + 1
    elapsed = max(1e-6, time.perf_counter() - t0)
    steps_per_sec = total_steps / elapsed
    ticks_per_sec = (total_steps * frame_skip) / elapsed
    print(
        f"[OK] Mindscape ({episodes} eps, heuristic + Self-Play): "
        f"{total_steps} RL steps ({total_steps * frame_skip} physics ticks) in {elapsed:.3f}s "
        f"=> {steps_per_sec:,.0f} RL steps/s | {ticks_per_sec:,.0f} physics ticks/s | winners={winners}"
    )

    # 3. Boss Arena Verification (dokkaebi_king — 대도깨비 왕 쇠뿔)
    boss_steps = 0
    t1 = time.perf_counter()
    with JangbaekArenaEnv(arena="boss", player_level=8, frame_skip=frame_skip, max_steps=200) as benv:
        obs, info = benv.reset(seed=999)
        assert len(obs) == benv.obs_dim
        done = False
        while not done:
            mask = list(benv.action_masks())
            act = pick_valid_action(rng, mask)
            obs, reward, terminated, truncated, info = benv.step(act)
            boss_steps += 1
            done = terminated or truncated
    b_elapsed = max(1e-6, time.perf_counter() - t1)
    print(
        f"[OK] Boss Arena (dokkaebi_king): {boss_steps} RL steps in {b_elapsed:.3f}s "
        f"({boss_steps / b_elapsed:,.0f} RL steps/s, winner={info.get('winner')}, "
        f"boss_hp={info.get('self_hp')}/{info.get('self_max_hp')}, "
        f"player_hp={info.get('player_hp')}/{info.get('player_max_hp')})"
    )
    print("=== [RL-Bridge] PASS: Headless C++ <-> Python Bridge Ready! ===")


def main() -> None:
    parser = argparse.ArgumentParser(description="Verify and benchmark the Jangbaek Headless RL Bridge.")
    parser.add_argument("--episodes", type=int, default=8, help="Number of Mindscape benchmark episodes")
    parser.add_argument("--frame-skip", type=int, default=4, help="Physics sub-steps per RL decision")
    args = parser.parse_args()
    run_benchmark(episodes=args.episodes, frame_skip=args.frame_skip)


if __name__ == "__main__":
    main()
