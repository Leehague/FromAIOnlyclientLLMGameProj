# 장백비록 RL 정책 종합 평가 & C++ 추론 정합성 리포트

> **종합 판정**: **✅ PASS** | **생성 시각**: `2026-12-06 21:27:22` | **Git HEAD**: `2932fb9` | **관측 규격**: `Mindscape 30d→8a`, `Boss 24d→8a`

이 문서는 **사람과 LLM이 동일한 단일 파일로 평가 결과를 즉시 파악**할 수 있도록 설계되었습니다. 상단은 시각화 표·ASCII 분포·진단 요약을 제공하며, 하단 `<details>` 블록에 LLM/CI용 정규 JSON 스냅샷(`jangbaek_rl_eval_v1`)을 포함합니다.

## 1. 종합 검증 체크리스트 및 진단 권고

| 상태 | 항목 | 측정 결과 | 통과 기준 |
| :---: | :--- | :--- | :--- |
| ✅ PASS | Python(PyTorch) ↔ C++ RLPolicyModel 수치·마스킹 일치성 | `max_diff=7.00e-07, mask_violations=0 (7 models)` | max_diff < 1e-4, argmax 100%, violations == 0 |
| ✅ PASS | 심상 거울 자아 챔피언 승률 (vs C++ 전술 휴리스틱) | `Champion 68.8% vs Random 0.0% (Δ+68.8%p, ret=+2.71)` | Champion >= 60% and lift >= +35%p over Random |
| ✅ PASS | 심상 거울 자아 액션 다양성 (Mode Collapse 방지) | `norm_entropy=0.80, top=IdleStrafe (34.0%)` | dominant < 90% and norm_entropy >= 0.35 |
| ✅ PASS | 심상 Self-Play 세대 진화 (Champion vs Stage 1) | `Champion win%=65.6% (W:5 L:0 D:11)` | Champion vs Stage 1 >= 55% |
| ✅ PASS | 대도깨비 왕 쇠뿔 전투 수행력 (boss_dokkaebi_king) | `vs_RL_Player(Lv4)=46.9%` | 최소 1개 기준선 이상 승률 >= 45% |
| ✅ PASS | 확장 관측 특징(투사체·장판·체력·거리·벽) 반응성 프로브 | `7/7 프로브에서 유의미한 정책 변화 (L1 >= 0.03)` | >= 5/7 프로브 반응 |

### 핵심 해석 및 다음 조치 권고
- 모든 2·3단계 정량/정합성 기준을 통과했습니다. 이제 `JangbaekRPG.exe` 인게임 A/B 체감 테스트로 재미와 난이도 곡선을 미세 조정하세요.

## 2. [3단계] Python(PyTorch) ↔ 실제 C++ `RLPolicyModel` 추론 정합성

`JangbaekRPG.exe --rl-env`의 `infer` IPC 명령으로 실제 컴파일된 C++ MLP 추론기와 PyTorch 출력 로짓·마스킹 Argmax를 직접 대조한 결과입니다.

| 모델 파일 | 아레나 | 차원 | 검증 샘플 | 최대 로짓 오차 | Argmax 일치율 | 마스킹 위반 | 판정 |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: | :---: |
| `experiments/balance_qa/boss_dokkaebi_king.json` | `boss` | `24d→8a` | 32 | `2.00e-07` | `100.0%` | `0` | ✅ PASS |
| `experiments/balance_qa/mirror_policy.json` | `mindscape` | `30d→8a` | 32 | `5.00e-07` | `100.0%` | `0` | ✅ PASS |
| `experiments/balance_qa/mirror_stage1.json` | `mindscape` | `30d→8a` | 32 | `1.00e-07` | `100.0%` | `0` | ✅ PASS |
| `experiments/balance_qa/mirror_stage2.json` | `mindscape` | `30d→8a` | 32 | `5.00e-07` | `100.0%` | `0` | ✅ PASS |
| `experiments/balance_qa/mirror_stage3.json` | `mindscape` | `30d→8a` | 32 | `7.00e-07` | `100.0%` | `0` | ✅ PASS |
| `experiments/balance_qa/mirror_stage4.json` | `mindscape` | `30d→8a` | 32 | `5.00e-07` | `100.0%` | `0` | ✅ PASS |
| `experiments/balance_qa/mirror_stage5.json` | `mindscape` | `30d→8a` | 32 | `5.00e-07` | `100.0%` | `0` | ✅ PASS |

## 3. [2단계] 심상 거울 자아 (`mindscape`) 성능 및 행동 분포

### 3.1 단계별 성장 곡선 (vs C++ 전술 휴리스틱)

| 정책 | Elo (메타) | 승/패/무 | 승률 | 평균 리턴 | 평균 스텝 | 정규화 엔트로피 | 최다 액션 |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: | :--- |
| `random_baseline` | - | `0/16/0` | **0.0%** | `-12.44` | `69.9` | `0.87` | `ChaseMelee` (24.0%) |
| `mirror_stage1` | 1213 | `5/11/0` | **31.2%** | `-5.78` | `157.3` | `0.75` | `RetreatKite` (41.1%) |
| `mirror_stage2` | 1484 | `9/7/0` | **56.2%** | `+1.52` | `197.6` | `0.73` | `RetreatKite` (43.5%) |
| `mirror_stage3` | 1661 | `7/9/0` | **43.8%** | `-1.42` | `195.6` | `0.77` | `RetreatKite` (36.1%) |
| `mirror_stage4` | 1805 | `7/9/0` | **43.8%** | `-0.73` | `166.8` | `0.78` | `IdleStrafe` (37.8%) |
| `mirror_stage5` | 1916 | `11/5/0` | **68.8%** | `+2.71` | `161.4` | `0.80` | `IdleStrafe` (34.0%) |
| `mirror_policy` | 1916 | `11/5/0` | **68.8%** | `+2.71` | `161.4` | `0.80` | `IdleStrafe` (34.0%) |
| `mirror_policy_vs_kite` | 1916 | `9/2/5` | **71.9%** | `-0.85` | `340.0` | `0.81` | `RetreatKite` (32.2%) |

### 3.2 Self-Play 세대 간 대결 (Champion vs 초기 세대)

| 매치업 | 승/패/무 | Champion 승률 | 평균 리턴 | 평균 스텝 |
| :--- | :---: | :---: | :---: | :---: |
| `mirror_policy vs mirror_stage1` | `5/0/11` | **65.6%** | `-8.35` | `340.0` |
| `mirror_policy vs mirror_stage3` | `1/4/11` | **40.6%** | `-10.51` | `336.9` |

### 3.3 심상 챔피언 (`mirror_policy.json`) 8종 액션 분포

```text
  IdleStrafe    | #####----------- |  34.0% (878)
  ChaseMelee    | #--------------- |   4.6% (118)
  MeleeSlash    | ####------------ |  26.7% (690)
  DashEvade     | ###------------- |  16.0% (414)
  CastSkill0    | #--------------- |   3.4% (87)
  CastSkill1    | ---------------- |   2.3% (60)
  CastSkill2    | ---------------- |   1.4% (35)
  RetreatKite   | ##-------------- |  11.7% (301)
```

## 4. [2단계] 대도깨비 왕 쇠뿔 (`boss_dokkaebi_king.json`) 평가

| 상대 플레이어 | 승/패/무 | 보스 승률 | 평균 리턴 | 평균 스텝 | 정규화 엔트로피 | 최다 액션 |
| :--- | :---: | :---: | :---: | :---: | :---: | :--- |
| `heuristic_rush_lv4` | `0/16/0` | **0.0%** | `-12.13` | `78.2` | `0.27` | `IdleReposition` (87.6%) |
| `heuristic_kite_lv4` | `8/7/1` | **53.1%** | `-0.32` | `340.0` | `0.18` | `IdleReposition` (92.6%) |
| `trained_rl_player_lv4` | `7/8/1` | **46.9%** | `-1.31` | `340.0` | `0.15` | `IdleReposition` (94.0%) |

### 4.1 보스 8종 액션 분포 (`trained_rl_player_lv4` 대전 기준)

```text
  IdleReposition  | ###############- |  94.0% (5115)
  ChaseAStar      | ---------------- |   1.2% (67)
  MeleeSlam       | ---------------- |   0.0% (0)
  FireballRing    | ---------------- |   0.9% (50)
  AoeTelegraph    | ---------------- |   2.7% (145)
  ChargeDash      | ---------------- |   0.0% (1)
  SummonMinions   | ---------------- |   1.1% (61)
  EnrageRoar      | ---------------- |   0.0% (1)
```

## 5. [2단계] 상황별 반응성 프로브 (Counterfactual Probes)

동일한 기준 상태에서 **특정 관측 특징(투사체·장판·체력·거리·벽)만 변화**시켰을 때 정책 확률 분포가 얼마나 민감하게 반응하는지 검증합니다.

| 아레나 | 시나리오 | 변화 전 최우선 액션 | 변화 후 최우선 액션 | L1 정책 변화량 | 주요 액션 확률 변화 |
| :---: | :--- | :--- | :--- | :---: | :--- |
| `mindscape` | 투사체 정면 접근 반응 (proj_prox 0→0.95) | `DashEvade` (25.2%) | `DashEvade` (24.5%) | ✅ `0.084` | `DashEvade` 25.2%→24.5% (-0.7%p), `RetreatKite` 3.4%→2.8% (-0.5%p), `IdleStrafe` 5.3%→7.1% (+1.8%p) |
| `mindscape` | 예고 장판 위험 구역 반응 (zone_in_danger 0→1) | `DashEvade` (25.2%) | `DashEvade` (29.7%) | ✅ `0.047` | `DashEvade` 25.2%→29.7% (+4.5%p), `RetreatKite` 3.4%→3.0% (-0.4%p), `ChaseMelee` 1.9%→1.5% (-0.4%p) |
| `mindscape` | 저체력 회복/방어 반응 (self_hp 80%→18%) | `DashEvade` (25.2%) | `DashEvade` (30.2%) | ✅ `0.065` | `CastSkill2` 13.6%→14.3% (+0.7%p), `DashEvade` 25.2%→30.2% (+5.0%p), `RetreatKite` 3.4%→2.3% (-1.1%p) |
| `mindscape` | 교전 거리 적응 (원거리 294px → 근접 35px) | `CastSkill0` (17.4%) | `DashEvade` (30.4%) | ✅ `0.294` | `MeleeSlash` 10.1%→9.0% (-1.2%p), `CastSkill0` 17.4%→17.2% (-0.2%p), `ChaseMelee` 13.3%→1.1% (-12.2%p) |
| `mindscape` | 벽/구석 인지 반응 (wall_N/S/W 1.0→0.05) | `DashEvade` (25.2%) | `DashEvade` (26.9%) | ✅ `0.065` | `ChaseMelee` 1.9%→3.0% (+1.1%p), `DashEvade` 25.2%→26.9% (+1.7%p), `RetreatKite` 3.4%→3.8% (+0.5%p) |
| `boss` | 보스 거리 적응 (원거리 234px → 근접 50px) | `SummonMinions` (21.3%) | `SummonMinions` (22.4%) | ✅ `0.031` | `MeleeSlam` 14.0%→12.4% (-1.6%p), `FireballRing` 17.0%→16.5% (-0.5%p), `ChargeDash` 7.4%→7.9% (+0.5%p) |
| `boss` | 보스 저체력 광폭화 인지 (hp 85%→42%, can_enrage=1) | `SummonMinions` (21.8%) | `SummonMinions` (19.2%) | ✅ `0.085` | `EnrageRoar` 11.8%→17.5% (+5.6%p), `AoeTelegraph` 20.4%→18.4% (-2.0%p), `FireballRing` 17.4%→14.4% (-3.0%p) |

---

<details>
<summary>🤖 LLM / 자동화 파이프라인용 정규 JSON 데이터 (jangbaek_rl_eval_v1)</summary>

<!-- RL_EVAL_REPORT_JSON_BEGIN -->
```json
{
  "schema_version": "jangbaek_rl_eval_v1",
  "meta": {
    "generated_at": "2026-12-06 21:27:22",
    "git_commit": "2932fb9",
    "protocol": "jangbaek_rl_v1",
    "mirror_obs_dim": 30,
    "mirror_action_dim": 8,
    "boss_obs_dim": 24,
    "boss_action_dim": 8,
    "episodes_per_benchmark": 16,
    "parity_samples_per_model": 32,
    "elapsed_sec": 26.09
  },
  "verdict": "PASS",
  "checks": [
    {
      "id": "cpp_inference_parity",
      "title": "Python(PyTorch) ↔ C++ RLPolicyModel 수치·마스킹 일치성",
      "status": "PASS",
      "metric": "max_diff=7.00e-07, mask_violations=0 (7 models)",
      "threshold": "max_diff < 1e-4, argmax 100%, violations == 0"
    },
    {
      "id": "mindscape_champion_strength",
      "title": "심상 거울 자아 챔피언 승률 (vs C++ 전술 휴리스틱)",
      "status": "PASS",
      "metric": "Champion 68.8% vs Random 0.0% (Δ+68.8%p, ret=+2.71)",
      "threshold": "Champion >= 60% and lift >= +35%p over Random"
    },
    {
      "id": "mindscape_action_diversity",
      "title": "심상 거울 자아 액션 다양성 (Mode Collapse 방지)",
      "status": "PASS",
      "metric": "norm_entropy=0.80, top=IdleStrafe (34.0%)",
      "threshold": "dominant < 90% and norm_entropy >= 0.35"
    },
    {
      "id": "mindscape_selfplay_progression",
      "title": "심상 Self-Play 세대 진화 (Champion vs Stage 1)",
      "status": "PASS",
      "metric": "Champion win%=65.6% (W:5 L:0 D:11)",
      "threshold": "Champion vs Stage 1 >= 55%"
    },
    {
      "id": "boss_combat_competence",
      "title": "대도깨비 왕 쇠뿔 전투 수행력 (boss_dokkaebi_king)",
      "status": "PASS",
      "metric": "vs_RL_Player(Lv4)=46.9%",
      "threshold": "최소 1개 기준선 이상 승률 >= 45%"
    },
    {
      "id": "counterfactual_feature_sensitivity",
      "title": "확장 관측 특징(투사체·장판·체력·거리·벽) 반응성 프로브",
      "status": "PASS",
      "metric": "7/7 프로브에서 유의미한 정책 변화 (L1 >= 0.03)",
      "threshold": ">= 5/7 프로브 반응"
    }
  ],
  "recommendations": [
    "모든 2·3단계 정량/정합성 기준을 통과했습니다. 이제 `JangbaekRPG.exe` 인게임 A/B 체감 테스트로 재미와 난이도 곡선을 미세 조정하세요."
  ],
  "cpp_parity": [
    {
      "model_file": "experiments/balance_qa/boss_dokkaebi_king.json",
      "model_id": "dokkaebi_king_balance_qa_ppo",
      "arena": "boss",
      "obs_dim": 24,
      "action_dim": 8,
      "training_episodes": 438,
      "elo_rating": 1484,
      "samples_tested": 32,
      "max_abs_logit_diff": 2e-07,
      "mean_abs_logit_diff": 0.0,
      "greedy_argmax_match_pct": 100.0,
      "cpp_mask_violations": 0,
      "ipc_avg_ms": 0.348,
      "status": "PASS"
    },
    {
      "model_file": "experiments/balance_qa/mirror_policy.json",
      "model_id": "mirror_self_champion_ppo",
      "arena": "mindscape",
      "obs_dim": 30,
      "action_dim": 8,
      "training_episodes": 526,
      "elo_rating": 1916,
      "samples_tested": 32,
      "max_abs_logit_diff": 5e-07,
      "mean_abs_logit_diff": 1e-07,
      "greedy_argmax_match_pct": 100.0,
      "cpp_mask_violations": 0,
      "ipc_avg_ms": 0.367,
      "status": "PASS"
    },
    {
      "model_file": "experiments/balance_qa/mirror_stage1.json",
      "model_id": "mirror_self_stage1_ppo",
      "arena": "mindscape",
      "obs_dim": 30,
      "action_dim": 8,
      "training_episodes": 100,
      "elo_rating": 1213,
      "samples_tested": 32,
      "max_abs_logit_diff": 1e-07,
      "mean_abs_logit_diff": 0.0,
      "greedy_argmax_match_pct": 100.0,
      "cpp_mask_violations": 0,
      "ipc_avg_ms": 0.398,
      "status": "PASS"
    },
    {
      "model_file": "experiments/balance_qa/mirror_stage2.json",
      "model_id": "mirror_self_stage2_ppo",
      "arena": "mindscape",
      "obs_dim": 30,
      "action_dim": 8,
      "training_episodes": 209,
      "elo_rating": 1484,
      "samples_tested": 32,
      "max_abs_logit_diff": 5e-07,
      "mean_abs_logit_diff": 1e-07,
      "greedy_argmax_match_pct": 100.0,
      "cpp_mask_violations": 0,
      "ipc_avg_ms": 0.362,
      "status": "PASS"
    },
    {
      "model_file": "experiments/balance_qa/mirror_stage3.json",
      "model_id": "mirror_self_stage3_ppo",
      "arena": "mindscape",
      "obs_dim": 30,
      "action_dim": 8,
      "training_episodes": 327,
      "elo_rating": 1661,
      "samples_tested": 32,
      "max_abs_logit_diff": 7e-07,
      "mean_abs_logit_diff": 1e-07,
      "greedy_argmax_match_pct": 100.0,
      "cpp_mask_violations": 0,
      "ipc_avg_ms": 0.342,
      "status": "PASS"
    },
    {
      "model_file": "experiments/balance_qa/mirror_stage4.json",
      "model_id": "mirror_self_stage4_ppo",
      "arena": "mindscape",
      "obs_dim": 30,
      "action_dim": 8,
      "training_episodes": 432,
      "elo_rating": 1805,
      "samples_tested": 32,
      "max_abs_logit_diff": 5e-07,
      "mean_abs_logit_diff": 1e-07,
      "greedy_argmax_match_pct": 100.0,
      "cpp_mask_violations": 0,
      "ipc_avg_ms": 0.338,
      "status": "PASS"
    },
    {
      "model_file": "experiments/balance_qa/mirror_stage5.json",
      "model_id": "mirror_self_stage5_ppo",
      "arena": "mindscape",
      "obs_dim": 30,
      "action_dim": 8,
      "training_episodes": 526,
      "elo_rating": 1916,
      "samples_tested": 32,
      "max_abs_logit_diff": 5e-07,
      "mean_abs_logit_diff": 1e-07,
      "greedy_argmax_match_pct": 100.0,
      "cpp_mask_violations": 0,
      "ipc_avg_ms": 0.328,
      "status": "PASS"
    }
  ],
  "mindscape": {
    "progression": [
      {
        "episodes": 16,
        "wins": 0,
        "losses": 16,
        "draws": 0,
        "win_rate_pct": 0.0,
        "mean_return": -12.44,
        "std_return": 1.021,
        "mean_steps": 69.9,
        "mask_violations": 0,
        "loadout_win_rates": {
          "thunder_stomp+crimson_barrage+aegis_heal": 0.0,
          "tiger_claw_slash+crimson_barrage+aegis_heal": 0.0,
          "tiger_claw_slash+ember_bolt+dosa_wind_ward": 0.0,
          "whirlwind_slash+ember_bolt+aegis_heal": 0.0,
          "whirlwind_slash+sanctuary_nova+battle_rush": 0.0,
          "whirlwind_slash+thunder_stomp+dosa_wind_ward": 0.0
        },
        "action_stats": {
          "total_actions": 1119,
          "entropy": 1.8089,
          "max_entropy": 2.0794,
          "normalized_entropy": 0.8699,
          "dominant_action": "ChaseMelee",
          "dominant_pct": 24.0,
          "mode_collapse": false,
          "distribution": {
            "IdleStrafe": {
              "count": 219,
              "pct": 19.6
            },
            "ChaseMelee": {
              "count": 269,
              "pct": 24.0
            },
            "MeleeSlash": {
              "count": 169,
              "pct": 15.1
            },
            "DashEvade": {
              "count": 110,
              "pct": 9.8
            },
            "CastSkill0": {
              "count": 34,
              "pct": 3.0
            },
            "CastSkill1": {
              "count": 35,
              "pct": 3.1
            },
            "CastSkill2": {
              "count": 23,
              "pct": 2.1
            },
            "RetreatKite": {
              "count": 260,
              "pct": 23.2
            }
          }
        },
        "name": "random_baseline",
        "elo_rating": null
      },
      {
        "episodes": 16,
        "wins": 5,
        "losses": 11,
        "draws": 0,
        "win_rate_pct": 31.2,
        "mean_return": -5.777,
        "std_return": 8.891,
        "mean_steps": 157.3,
        "mask_violations": 0,
        "loadout_win_rates": {
          "thunder_stomp+crimson_barrage+aegis_heal": 33.3,
          "tiger_claw_slash+crimson_barrage+aegis_heal": 100.0,
          "tiger_claw_slash+ember_bolt+dosa_wind_ward": 33.3,
          "whirlwind_slash+ember_bolt+aegis_heal": 33.3,
          "whirlwind_slash+sanctuary_nova+battle_rush": 0.0,
          "whirlwind_slash+thunder_stomp+dosa_wind_ward": 0.0
        },
        "action_stats": {
          "total_actions": 2517,
          "entropy": 1.5624,
          "max_entropy": 2.0794,
          "normalized_entropy": 0.7513,
          "dominant_action": "RetreatKite",
          "dominant_pct": 41.1,
          "mode_collapse": false,
          "distribution": {
            "IdleStrafe": {
              "count": 162,
              "pct": 6.4
            },
            "ChaseMelee": {
              "count": 119,
              "pct": 4.7
            },
            "MeleeSlash": {
              "count": 664,
              "pct": 26.4
            },
            "DashEvade": {
              "count": 376,
              "pct": 14.9
            },
            "CastSkill0": {
              "count": 80,
              "pct": 3.2
            },
            "CastSkill1": {
              "count": 59,
              "pct": 2.3
            },
            "CastSkill2": {
              "count": 23,
              "pct": 0.9
            },
            "RetreatKite": {
              "count": 1034,
              "pct": 41.1
            }
          }
        },
        "name": "mirror_stage1",
        "elo_rating": 1213
      },
      {
        "episodes": 16,
        "wins": 9,
        "losses": 7,
        "draws": 0,
        "win_rate_pct": 56.2,
        "mean_return": 1.519,
        "std_return": 10.581,
        "mean_steps": 197.6,
        "mask_violations": 0,
        "loadout_win_rates": {
          "thunder_stomp+crimson_barrage+aegis_heal": 33.3,
          "tiger_claw_slash+crimson_barrage+aegis_heal": 50.0,
          "tiger_claw_slash+ember_bolt+dosa_wind_ward": 100.0,
          "whirlwind_slash+ember_bolt+aegis_heal": 33.3,
          "whirlwind_slash+sanctuary_nova+battle_rush": 66.7,
          "whirlwind_slash+thunder_stomp+dosa_wind_ward": 50.0
        },
        "action_stats": {
          "total_actions": 3162,
          "entropy": 1.5099,
          "max_entropy": 2.0794,
          "normalized_entropy": 0.7261,
          "dominant_action": "RetreatKite",
          "dominant_pct": 43.5,
          "mode_collapse": false,
          "distribution": {
            "IdleStrafe": {
              "count": 148,
              "pct": 4.7
            },
            "ChaseMelee": {
              "count": 112,
              "pct": 3.5
            },
            "MeleeSlash": {
              "count": 782,
              "pct": 24.7
            },
            "DashEvade": {
              "count": 544,
              "pct": 17.2
            },
            "CastSkill0": {
              "count": 99,
              "pct": 3.1
            },
            "CastSkill1": {
              "count": 66,
              "pct": 2.1
            },
            "CastSkill2": {
              "count": 34,
              "pct": 1.1
            },
            "RetreatKite": {
              "count": 1377,
              "pct": 43.5
            }
          }
        },
        "name": "mirror_stage2",
        "elo_rating": 1484
      },
      {
        "episodes": 16,
        "wins": 7,
        "losses": 9,
        "draws": 0,
        "win_rate_pct": 43.8,
        "mean_return": -1.423,
        "std_return": 9.601,
        "mean_steps": 195.6,
        "mask_violations": 0,
        "loadout_win_rates": {
          "thunder_stomp+crimson_barrage+aegis_heal": 66.7,
          "tiger_claw_slash+crimson_barrage+aegis_heal": 50.0,
          "tiger_claw_slash+ember_bolt+dosa_wind_ward": 66.7,
          "whirlwind_slash+ember_bolt+aegis_heal": 33.3,
          "whirlwind_slash+sanctuary_nova+battle_rush": 0.0,
          "whirlwind_slash+thunder_stomp+dosa_wind_ward": 50.0
        },
        "action_stats": {
          "total_actions": 3129,
          "entropy": 1.6108,
          "max_entropy": 2.0794,
          "normalized_entropy": 0.7747,
          "dominant_action": "RetreatKite",
          "dominant_pct": 36.1,
          "mode_collapse": false,
          "distribution": {
            "IdleStrafe": {
              "count": 286,
              "pct": 9.1
            },
            "ChaseMelee": {
              "count": 110,
              "pct": 3.5
            },
            "MeleeSlash": {
              "count": 853,
              "pct": 27.3
            },
            "DashEvade": {
              "count": 543,
              "pct": 17.4
            },
            "CastSkill0": {
              "count": 105,
              "pct": 3.4
            },
            "CastSkill1": {
              "count": 62,
              "pct": 2.0
            },
            "CastSkill2": {
              "count": 41,
              "pct": 1.3
            },
            "RetreatKite": {
              "count": 1129,
              "pct": 36.1
            }
          }
        },
        "name": "mirror_stage3",
        "elo_rating": 1661
      },
      {
        "episodes": 16,
        "wins": 7,
        "losses": 9,
        "draws": 0,
        "win_rate_pct": 43.8,
        "mean_return": -0.734,
        "std_return": 9.953,
        "mean_steps": 166.8,
        "mask_violations": 0,
        "loadout_win_rates": {
          "thunder_stomp+crimson_barrage+aegis_heal": 66.7,
          "tiger_claw_slash+crimson_barrage+aegis_heal": 0.0,
          "tiger_claw_slash+ember_bolt+dosa_wind_ward": 100.0,
          "whirlwind_slash+ember_bolt+aegis_heal": 0.0,
          "whirlwind_slash+sanctuary_nova+battle_rush": 0.0,
          "whirlwind_slash+thunder_stomp+dosa_wind_ward": 100.0
        },
        "action_stats": {
          "total_actions": 2669,
          "entropy": 1.6177,
          "max_entropy": 2.0794,
          "normalized_entropy": 0.778,
          "dominant_action": "IdleStrafe",
          "dominant_pct": 37.8,
          "mode_collapse": false,
          "distribution": {
            "IdleStrafe": {
              "count": 1010,
              "pct": 37.8
            },
            "ChaseMelee": {
              "count": 114,
              "pct": 4.3
            },
            "MeleeSlash": {
              "count": 699,
              "pct": 26.2
            },
            "DashEvade": {
              "count": 420,
              "pct": 15.7
            },
            "CastSkill0": {
              "count": 90,
              "pct": 3.4
            },
            "CastSkill1": {
              "count": 57,
              "pct": 2.1
            },
            "CastSkill2": {
              "count": 37,
              "pct": 1.4
            },
            "RetreatKite": {
              "count": 242,
              "pct": 9.1
            }
          }
        },
        "name": "mirror_stage4",
        "elo_rating": 1805
      },
      {
        "episodes": 16,
        "wins": 11,
        "losses": 5,
        "draws": 0,
        "win_rate_pct": 68.8,
        "mean_return": 2.705,
        "std_return": 10.197,
        "mean_steps": 161.4,
        "mask_violations": 0,
        "loadout_win_rates": {
          "thunder_stomp+crimson_barrage+aegis_heal": 66.7,
          "tiger_claw_slash+crimson_barrage+aegis_heal": 100.0,
          "tiger_claw_slash+ember_bolt+dosa_wind_ward": 100.0,
          "whirlwind_slash+ember_bolt+aegis_heal": 100.0,
          "whirlwind_slash+sanctuary_nova+battle_rush": 33.3,
          "whirlwind_slash+thunder_stomp+dosa_wind_ward": 0.0
        },
        "action_stats": {
          "total_actions": 2583,
          "entropy": 1.6642,
          "max_entropy": 2.0794,
          "normalized_entropy": 0.8003,
          "dominant_action": "IdleStrafe",
          "dominant_pct": 34.0,
          "mode_collapse": false,
          "distribution": {
            "IdleStrafe": {
              "count": 878,
              "pct": 34.0
            },
            "ChaseMelee": {
              "count": 118,
              "pct": 4.6
            },
            "MeleeSlash": {
              "count": 690,
              "pct": 26.7
            },
            "DashEvade": {
              "count": 414,
              "pct": 16.0
            },
            "CastSkill0": {
              "count": 87,
              "pct": 3.4
            },
            "CastSkill1": {
              "count": 60,
              "pct": 2.3
            },
            "CastSkill2": {
              "count": 35,
              "pct": 1.4
            },
            "RetreatKite": {
              "count": 301,
              "pct": 11.7
            }
          }
        },
        "name": "mirror_stage5",
        "elo_rating": 1916
      },
      {
        "episodes": 16,
        "wins": 11,
        "losses": 5,
        "draws": 0,
        "win_rate_pct": 68.8,
        "mean_return": 2.705,
        "std_return": 10.197,
        "mean_steps": 161.4,
        "mask_violations": 0,
        "loadout_win_rates": {
          "thunder_stomp+crimson_barrage+aegis_heal": 66.7,
          "tiger_claw_slash+crimson_barrage+aegis_heal": 100.0,
          "tiger_claw_slash+ember_bolt+dosa_wind_ward": 100.0,
          "whirlwind_slash+ember_bolt+aegis_heal": 100.0,
          "whirlwind_slash+sanctuary_nova+battle_rush": 33.3,
          "whirlwind_slash+thunder_stomp+dosa_wind_ward": 0.0
        },
        "action_stats": {
          "total_actions": 2583,
          "entropy": 1.6642,
          "max_entropy": 2.0794,
          "normalized_entropy": 0.8003,
          "dominant_action": "IdleStrafe",
          "dominant_pct": 34.0,
          "mode_collapse": false,
          "distribution": {
            "IdleStrafe": {
              "count": 878,
              "pct": 34.0
            },
            "ChaseMelee": {
              "count": 118,
              "pct": 4.6
            },
            "MeleeSlash": {
              "count": 690,
              "pct": 26.7
            },
            "DashEvade": {
              "count": 414,
              "pct": 16.0
            },
            "CastSkill0": {
              "count": 87,
              "pct": 3.4
            },
            "CastSkill1": {
              "count": 60,
              "pct": 2.3
            },
            "CastSkill2": {
              "count": 35,
              "pct": 1.4
            },
            "RetreatKite": {
              "count": 301,
              "pct": 11.7
            }
          }
        },
        "name": "mirror_policy",
        "elo_rating": 1916
      },
      {
        "episodes": 16,
        "wins": 9,
        "losses": 2,
        "draws": 5,
        "win_rate_pct": 71.9,
        "mean_return": -0.852,
        "std_return": 1.583,
        "mean_steps": 340.0,
        "mask_violations": 0,
        "loadout_win_rates": {
          "thunder_stomp+crimson_barrage+aegis_heal": 100.0,
          "tiger_claw_slash+crimson_barrage+aegis_heal": 100.0,
          "tiger_claw_slash+ember_bolt+dosa_wind_ward": 100.0,
          "whirlwind_slash+ember_bolt+aegis_heal": 16.7,
          "whirlwind_slash+sanctuary_nova+battle_rush": 66.7,
          "whirlwind_slash+thunder_stomp+dosa_wind_ward": 50.0
        },
        "action_stats": {
          "total_actions": 5440,
          "entropy": 1.6881,
          "max_entropy": 2.0794,
          "normalized_entropy": 0.8118,
          "dominant_action": "RetreatKite",
          "dominant_pct": 32.2,
          "mode_collapse": false,
          "distribution": {
            "IdleStrafe": {
              "count": 1342,
              "pct": 24.7
            },
            "ChaseMelee": {
              "count": 466,
              "pct": 8.6
            },
            "MeleeSlash": {
              "count": 711,
              "pct": 13.1
            },
            "DashEvade": {
              "count": 879,
              "pct": 16.2
            },
            "CastSkill0": {
              "count": 166,
              "pct": 3.1
            },
            "CastSkill1": {
              "count": 79,
              "pct": 1.5
            },
            "CastSkill2": {
              "count": 44,
              "pct": 0.8
            },
            "RetreatKite": {
              "count": 1753,
              "pct": 32.2
            }
          }
        },
        "name": "mirror_policy_vs_kite",
        "elo_rating": 1916
      }
    ],
    "head_to_head": [
      {
        "episodes": 16,
        "wins": 5,
        "losses": 0,
        "draws": 11,
        "win_rate_pct": 65.6,
        "mean_return": -8.35,
        "std_return": 2.084,
        "mean_steps": 340.0,
        "mask_violations": 0,
        "loadout_win_rates": {
          "thunder_stomp+crimson_barrage+aegis_heal": 50.0,
          "tiger_claw_slash+crimson_barrage+aegis_heal": 50.0,
          "tiger_claw_slash+ember_bolt+dosa_wind_ward": 100.0,
          "whirlwind_slash+ember_bolt+aegis_heal": 66.7,
          "whirlwind_slash+sanctuary_nova+battle_rush": 66.7,
          "whirlwind_slash+thunder_stomp+dosa_wind_ward": 50.0
        },
        "action_stats": {
          "total_actions": 5440,
          "entropy": 1.4543,
          "max_entropy": 2.0794,
          "normalized_entropy": 0.6994,
          "dominant_action": "IdleStrafe",
          "dominant_pct": 50.0,
          "mode_collapse": false,
          "distribution": {
            "IdleStrafe": {
              "count": 2722,
              "pct": 50.0
            },
            "ChaseMelee": {
              "count": 1233,
              "pct": 22.7
            },
            "MeleeSlash": {
              "count": 260,
              "pct": 4.8
            },
            "DashEvade": {
              "count": 552,
              "pct": 10.1
            },
            "CastSkill0": {
              "count": 163,
              "pct": 3.0
            },
            "CastSkill1": {
              "count": 89,
              "pct": 1.6
            },
            "CastSkill2": {
              "count": 38,
              "pct": 0.7
            },
            "RetreatKite": {
              "count": 383,
              "pct": 7.0
            }
          }
        },
        "matchup": "mirror_policy vs mirror_stage1"
      },
      {
        "episodes": 16,
        "wins": 1,
        "losses": 4,
        "draws": 11,
        "win_rate_pct": 40.6,
        "mean_return": -10.513,
        "std_return": 4.103,
        "mean_steps": 336.9,
        "mask_violations": 0,
        "loadout_win_rates": {
          "thunder_stomp+crimson_barrage+aegis_heal": 50.0,
          "tiger_claw_slash+crimson_barrage+aegis_heal": 50.0,
          "tiger_claw_slash+ember_bolt+dosa_wind_ward": 33.3,
          "whirlwind_slash+ember_bolt+aegis_heal": 16.7,
          "whirlwind_slash+sanctuary_nova+battle_rush": 50.0,
          "whirlwind_slash+thunder_stomp+dosa_wind_ward": 50.0
        },
        "action_stats": {
          "total_actions": 5390,
          "entropy": 1.4986,
          "max_entropy": 2.0794,
          "normalized_entropy": 0.7207,
          "dominant_action": "IdleStrafe",
          "dominant_pct": 48.1,
          "mode_collapse": false,
          "distribution": {
            "IdleStrafe": {
              "count": 2593,
              "pct": 48.1
            },
            "ChaseMelee": {
              "count": 1211,
              "pct": 22.5
            },
            "MeleeSlash": {
              "count": 341,
              "pct": 6.3
            },
            "DashEvade": {
              "count": 551,
              "pct": 10.2
            },
            "CastSkill0": {
              "count": 165,
              "pct": 3.1
            },
            "CastSkill1": {
              "count": 90,
              "pct": 1.7
            },
            "CastSkill2": {
              "count": 38,
              "pct": 0.7
            },
            "RetreatKite": {
              "count": 401,
              "pct": 7.4
            }
          }
        },
        "matchup": "mirror_policy vs mirror_stage3"
      }
    ]
  },
  "boss": {
    "matchups": [
      {
        "episodes": 16,
        "wins": 0,
        "losses": 16,
        "draws": 0,
        "win_rate_pct": 0.0,
        "mean_return": -12.129,
        "std_return": 0.241,
        "mean_steps": 78.2,
        "mask_violations": 0,
        "loadout_win_rates": {
          "thunder_stomp+crimson_barrage+aegis_heal": 0.0,
          "tiger_claw_slash+crimson_barrage+aegis_heal": 0.0,
          "tiger_claw_slash+ember_bolt+dosa_wind_ward": 0.0,
          "whirlwind_slash+ember_bolt+aegis_heal": 0.0,
          "whirlwind_slash+sanctuary_nova+battle_rush": 0.0,
          "whirlwind_slash+thunder_stomp+dosa_wind_ward": 0.0
        },
        "action_stats": {
          "total_actions": 1251,
          "entropy": 0.5655,
          "max_entropy": 2.0794,
          "normalized_entropy": 0.2719,
          "dominant_action": "IdleReposition",
          "dominant_pct": 87.6,
          "mode_collapse": false,
          "distribution": {
            "IdleReposition": {
              "count": 1096,
              "pct": 87.6
            },
            "ChaseAStar": {
              "count": 40,
              "pct": 3.2
            },
            "MeleeSlam": {
              "count": 0,
              "pct": 0.0
            },
            "FireballRing": {
              "count": 39,
              "pct": 3.1
            },
            "AoeTelegraph": {
              "count": 41,
              "pct": 3.3
            },
            "ChargeDash": {
              "count": 0,
              "pct": 0.0
            },
            "SummonMinions": {
              "count": 19,
              "pct": 1.5
            },
            "EnrageRoar": {
              "count": 16,
              "pct": 1.3
            }
          }
        },
        "opponent": "heuristic_rush_lv4"
      },
      {
        "episodes": 16,
        "wins": 8,
        "losses": 7,
        "draws": 1,
        "win_rate_pct": 53.1,
        "mean_return": -0.318,
        "std_return": 1.079,
        "mean_steps": 340.0,
        "mask_violations": 0,
        "loadout_win_rates": {
          "thunder_stomp+crimson_barrage+aegis_heal": 33.3,
          "tiger_claw_slash+crimson_barrage+aegis_heal": 50.0,
          "tiger_claw_slash+ember_bolt+dosa_wind_ward": 50.0,
          "whirlwind_slash+ember_bolt+aegis_heal": 66.7,
          "whirlwind_slash+sanctuary_nova+battle_rush": 33.3,
          "whirlwind_slash+thunder_stomp+dosa_wind_ward": 100.0
        },
        "action_stats": {
          "total_actions": 5440,
          "entropy": 0.3671,
          "max_entropy": 2.0794,
          "normalized_entropy": 0.1766,
          "dominant_action": "IdleReposition",
          "dominant_pct": 92.6,
          "mode_collapse": true,
          "distribution": {
            "IdleReposition": {
              "count": 5037,
              "pct": 92.6
            },
            "ChaseAStar": {
              "count": 85,
              "pct": 1.6
            },
            "MeleeSlam": {
              "count": 0,
              "pct": 0.0
            },
            "FireballRing": {
              "count": 117,
              "pct": 2.2
            },
            "AoeTelegraph": {
              "count": 133,
              "pct": 2.4
            },
            "ChargeDash": {
              "count": 0,
              "pct": 0.0
            },
            "SummonMinions": {
              "count": 64,
              "pct": 1.2
            },
            "EnrageRoar": {
              "count": 4,
              "pct": 0.1
            }
          }
        },
        "opponent": "heuristic_kite_lv4"
      },
      {
        "episodes": 16,
        "wins": 7,
        "losses": 8,
        "draws": 1,
        "win_rate_pct": 46.9,
        "mean_return": -1.31,
        "std_return": 1.051,
        "mean_steps": 340.0,
        "mask_violations": 0,
        "loadout_win_rates": {
          "thunder_stomp+crimson_barrage+aegis_heal": 0.0,
          "tiger_claw_slash+crimson_barrage+aegis_heal": 0.0,
          "tiger_claw_slash+ember_bolt+dosa_wind_ward": 33.3,
          "whirlwind_slash+ember_bolt+aegis_heal": 66.7,
          "whirlwind_slash+sanctuary_nova+battle_rush": 100.0,
          "whirlwind_slash+thunder_stomp+dosa_wind_ward": 75.0
        },
        "action_stats": {
          "total_actions": 5440,
          "entropy": 0.3053,
          "max_entropy": 2.0794,
          "normalized_entropy": 0.1468,
          "dominant_action": "IdleReposition",
          "dominant_pct": 94.0,
          "mode_collapse": true,
          "distribution": {
            "IdleReposition": {
              "count": 5115,
              "pct": 94.0
            },
            "ChaseAStar": {
              "count": 67,
              "pct": 1.2
            },
            "MeleeSlam": {
              "count": 0,
              "pct": 0.0
            },
            "FireballRing": {
              "count": 50,
              "pct": 0.9
            },
            "AoeTelegraph": {
              "count": 145,
              "pct": 2.7
            },
            "ChargeDash": {
              "count": 1,
              "pct": 0.0
            },
            "SummonMinions": {
              "count": 61,
              "pct": 1.1
            },
            "EnrageRoar": {
              "count": 1,
              "pct": 0.0
            }
          }
        },
        "opponent": "trained_rl_player_lv4"
      }
    ]
  },
  "behavioral_probes": [
    {
      "id": "mirror_projectile_threat",
      "arena": "mindscape",
      "title": "투사체 정면 접근 반응 (proj_prox 0→0.95)",
      "before_top_action": "DashEvade",
      "before_top_pct": 25.2,
      "after_top_action": "DashEvade",
      "after_top_pct": 24.5,
      "l1_policy_shift": 0.0841,
      "responsive": true,
      "watch_actions": {
        "DashEvade": {
          "before_pct": 25.2,
          "after_pct": 24.5,
          "delta_pct": -0.7
        },
        "RetreatKite": {
          "before_pct": 3.4,
          "after_pct": 2.8,
          "delta_pct": -0.5
        },
        "IdleStrafe": {
          "before_pct": 5.3,
          "after_pct": 7.1,
          "delta_pct": 1.8
        }
      }
    },
    {
      "id": "mirror_telegraph_danger",
      "arena": "mindscape",
      "title": "예고 장판 위험 구역 반응 (zone_in_danger 0→1)",
      "before_top_action": "DashEvade",
      "before_top_pct": 25.2,
      "after_top_action": "DashEvade",
      "after_top_pct": 29.7,
      "l1_policy_shift": 0.0473,
      "responsive": true,
      "watch_actions": {
        "DashEvade": {
          "before_pct": 25.2,
          "after_pct": 29.7,
          "delta_pct": 4.5
        },
        "RetreatKite": {
          "before_pct": 3.4,
          "after_pct": 3.0,
          "delta_pct": -0.4
        },
        "ChaseMelee": {
          "before_pct": 1.9,
          "after_pct": 1.5,
          "delta_pct": -0.4
        }
      }
    },
    {
      "id": "mirror_low_hp_recovery",
      "arena": "mindscape",
      "title": "저체력 회복/방어 반응 (self_hp 80%→18%)",
      "before_top_action": "DashEvade",
      "before_top_pct": 25.2,
      "after_top_action": "DashEvade",
      "after_top_pct": 30.2,
      "l1_policy_shift": 0.0651,
      "responsive": true,
      "watch_actions": {
        "CastSkill2": {
          "before_pct": 13.6,
          "after_pct": 14.3,
          "delta_pct": 0.7
        },
        "DashEvade": {
          "before_pct": 25.2,
          "after_pct": 30.2,
          "delta_pct": 5.0
        },
        "RetreatKite": {
          "before_pct": 3.4,
          "after_pct": 2.3,
          "delta_pct": -1.1
        }
      }
    },
    {
      "id": "mirror_range_adaptation",
      "arena": "mindscape",
      "title": "교전 거리 적응 (원거리 294px → 근접 35px)",
      "before_top_action": "CastSkill0",
      "before_top_pct": 17.4,
      "after_top_action": "DashEvade",
      "after_top_pct": 30.4,
      "l1_policy_shift": 0.2937,
      "responsive": true,
      "watch_actions": {
        "MeleeSlash": {
          "before_pct": 10.1,
          "after_pct": 9.0,
          "delta_pct": -1.2
        },
        "CastSkill0": {
          "before_pct": 17.4,
          "after_pct": 17.2,
          "delta_pct": -0.2
        },
        "ChaseMelee": {
          "before_pct": 13.3,
          "after_pct": 1.1,
          "delta_pct": -12.2
        }
      }
    },
    {
      "id": "mirror_wall_awareness",
      "arena": "mindscape",
      "title": "벽/구석 인지 반응 (wall_N/S/W 1.0→0.05)",
      "before_top_action": "DashEvade",
      "before_top_pct": 25.2,
      "after_top_action": "DashEvade",
      "after_top_pct": 26.9,
      "l1_policy_shift": 0.0649,
      "responsive": true,
      "watch_actions": {
        "ChaseMelee": {
          "before_pct": 1.9,
          "after_pct": 3.0,
          "delta_pct": 1.1
        },
        "DashEvade": {
          "before_pct": 25.2,
          "after_pct": 26.9,
          "delta_pct": 1.7
        },
        "RetreatKite": {
          "before_pct": 3.4,
          "after_pct": 3.8,
          "delta_pct": 0.5
        }
      }
    },
    {
      "id": "boss_range_adaptation",
      "arena": "boss",
      "title": "보스 거리 적응 (원거리 234px → 근접 50px)",
      "before_top_action": "SummonMinions",
      "before_top_pct": 21.3,
      "after_top_action": "SummonMinions",
      "after_top_pct": 22.4,
      "l1_policy_shift": 0.0306,
      "responsive": true,
      "watch_actions": {
        "MeleeSlam": {
          "before_pct": 14.0,
          "after_pct": 12.4,
          "delta_pct": -1.6
        },
        "FireballRing": {
          "before_pct": 17.0,
          "after_pct": 16.5,
          "delta_pct": -0.5
        },
        "ChargeDash": {
          "before_pct": 7.4,
          "after_pct": 7.9,
          "delta_pct": 0.5
        }
      }
    },
    {
      "id": "boss_enrage_readiness",
      "arena": "boss",
      "title": "보스 저체력 광폭화 인지 (hp 85%→42%, can_enrage=1)",
      "before_top_action": "SummonMinions",
      "before_top_pct": 21.8,
      "after_top_action": "SummonMinions",
      "after_top_pct": 19.2,
      "l1_policy_shift": 0.085,
      "responsive": true,
      "watch_actions": {
        "EnrageRoar": {
          "before_pct": 11.8,
          "after_pct": 17.5,
          "delta_pct": 5.6
        },
        "AoeTelegraph": {
          "before_pct": 20.4,
          "after_pct": 18.4,
          "delta_pct": -2.0
        },
        "FireballRing": {
          "before_pct": 17.4,
          "after_pct": 14.4,
          "delta_pct": -3.0
        }
      }
    }
  ]
}
```
<!-- RL_EVAL_REPORT_JSON_END -->

</details>
