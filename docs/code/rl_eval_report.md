# 장백비록 RL 정책 종합 평가 & C++ 추론 정합성 리포트

> **종합 판정**: **❌ FAIL** | **생성 시각**: `2026-12-06 21:32:50` | **Git HEAD**: `2932fb9` | **관측 규격**: `Mindscape 30d→8a`, `Boss 24d→8a`

이 문서는 **사람과 LLM이 동일한 단일 파일로 평가 결과를 즉시 파악**할 수 있도록 설계되었습니다. 상단은 시각화 표·ASCII 분포·진단 요약을 제공하며, 하단 `<details>` 블록에 LLM/CI용 정규 JSON 스냅샷(`jangbaek_rl_eval_v1`)을 포함합니다.

## 1. 종합 검증 체크리스트 및 진단 권고

| 상태 | 항목 | 측정 결과 | 통과 기준 |
| :---: | :--- | :--- | :--- |
| ✅ PASS | Python(PyTorch) ↔ C++ RLPolicyModel 수치·마스킹 일치성 | `max_diff=7.00e-07, mask_violations=0 (7 models)` | max_diff < 1e-4, argmax 100%, violations == 0 |
| ⚠️ WARN | 심상 거울 자아 챔피언 승률 (vs C++ 전술 휴리스틱) | `Champion 43.8% vs Random 0.0% (Δ+43.8%p, ret=-1.99)` | Champion >= 60% and lift >= +35%p over Random |
| ✅ PASS | 심상 거울 자아 액션 다양성 (Mode Collapse 방지) | `norm_entropy=0.78, top=RetreatKite (41.4%)` | dominant < 90% and norm_entropy >= 0.35 |
| ✅ PASS | 심상 Self-Play 세대 진화 (Champion vs Stage 1) | `Champion win%=68.8% (W:8 L:2 D:6)` | Champion vs Stage 1 >= 55% |
| ❌ FAIL | 대도깨비 왕 쇠뿔 전투 수행력 (boss_dokkaebi_king) | `vs_RL_Player(Lv4)=12.5%` | 최소 1개 기준선 이상 승률 >= 45% |
| ✅ PASS | 확장 관측 특징(투사체·장판·체력·거리·벽) 반응성 프로브 | `7/7 프로브에서 유의미한 정책 변화 (L1 >= 0.03)` | >= 5/7 프로브 반응 |

### 핵심 해석 및 다음 조치 권고
- 심상 거울 자아의 대 휴리스틱 승률이 목표치(60%) 미만입니다. `--mirror-steps`를 늘리거나 1단계 커리큘럼 비율을 높이세요.

## 2. [3단계] Python(PyTorch) ↔ 실제 C++ `RLPolicyModel` 추론 정합성

`JangbaekRPG.exe --rl-env`의 `infer` IPC 명령으로 실제 컴파일된 C++ MLP 추론기와 PyTorch 출력 로짓·마스킹 Argmax를 직접 대조한 결과입니다.

| 모델 파일 | 아레나 | 차원 | 검증 샘플 | 최대 로짓 오차 | Argmax 일치율 | 마스킹 위반 | 판정 |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: | :---: |
| `data/rl_models/boss_dokkaebi_king.json` | `boss` | `24d→8a` | 32 | `4.00e-07` | `100.0%` | `0` | ✅ PASS |
| `data/rl_models/mirror_policy.json` | `mindscape` | `30d→8a` | 32 | `7.00e-07` | `100.0%` | `0` | ✅ PASS |
| `data/rl_models/mirror_stage1.json` | `mindscape` | `30d→8a` | 32 | `2.00e-07` | `100.0%` | `0` | ✅ PASS |
| `data/rl_models/mirror_stage2.json` | `mindscape` | `30d→8a` | 32 | `3.00e-07` | `100.0%` | `0` | ✅ PASS |
| `data/rl_models/mirror_stage3.json` | `mindscape` | `30d→8a` | 32 | `5.00e-07` | `100.0%` | `0` | ✅ PASS |
| `data/rl_models/mirror_stage4.json` | `mindscape` | `30d→8a` | 32 | `7.00e-07` | `100.0%` | `0` | ✅ PASS |
| `data/rl_models/mirror_stage5.json` | `mindscape` | `30d→8a` | 32 | `7.00e-07` | `100.0%` | `0` | ✅ PASS |

## 3. [2단계] 심상 거울 자아 (`mindscape`) 성능 및 행동 분포

### 3.1 단계별 성장 곡선 (vs C++ 전술 휴리스틱)

| 정책 | Elo (메타) | 승/패/무 | 승률 | 평균 리턴 | 평균 스텝 | 정규화 엔트로피 | 최다 액션 |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: | :--- |
| `random_baseline` | - | `0/16/0` | **0.0%** | `-12.44` | `69.9` | `0.87` | `ChaseMelee` (24.0%) |
| `mirror_stage1` | 1150 | `0/16/0` | **0.0%** | `-11.29` | `40.6` | `0.48` | `ChaseMelee` (60.9%) |
| `mirror_stage2` | 1387 | `7/9/0` | **43.8%** | `-0.71` | `106.8` | `0.85` | `IdleStrafe` (31.2%) |
| `mirror_stage3` | 1694 | `4/12/0` | **25.0%** | `-5.93` | `148.6` | `0.76` | `RetreatKite` (41.7%) |
| `mirror_stage4` | 1717 | `6/10/0` | **37.5%** | `-3.61` | `133.6` | `0.78` | `RetreatKite` (32.9%) |
| `mirror_stage5` | 1916 | `7/9/0` | **43.8%** | `-1.99` | `170.1` | `0.78` | `RetreatKite` (41.4%) |
| `mirror_policy` | 1916 | `7/9/0` | **43.8%** | `-1.99` | `170.1` | `0.78` | `RetreatKite` (41.4%) |
| `mirror_policy_vs_kite` | 1916 | `10/4/2` | **68.8%** | `+2.13` | `333.4` | `0.54` | `ChaseMelee` (62.3%) |

### 3.2 Self-Play 세대 간 대결 (Champion vs 초기 세대)

| 매치업 | 승/패/무 | Champion 승률 | 평균 리턴 | 평균 스텝 |
| :--- | :---: | :---: | :---: | :---: |
| `mirror_policy vs mirror_stage1` | `8/2/6` | **68.8%** | `+2.98` | `330.6` |
| `mirror_policy vs mirror_stage3` | `4/2/10` | **56.2%** | `+0.72` | `340.0` |

### 3.3 심상 챔피언 (`mirror_policy.json`) 8종 액션 분포

```text
  IdleStrafe    | #--------------- |   4.6% (126)
  ChaseMelee    | ###------------- |  17.3% (472)
  MeleeSlash    | ##-------------- |  13.0% (353)
  DashEvade     | ###------------- |  17.0% (463)
  CastSkill0    | #--------------- |   3.2% (88)
  CastSkill1    | ---------------- |   2.1% (56)
  CastSkill2    | ---------------- |   1.4% (37)
  RetreatKite   | #######--------- |  41.4% (1127)
```

## 4. [2단계] 대도깨비 왕 쇠뿔 (`boss_dokkaebi_king.json`) 평가

| 상대 플레이어 | 승/패/무 | 보스 승률 | 평균 리턴 | 평균 스텝 | 정규화 엔트로피 | 최다 액션 |
| :--- | :---: | :---: | :---: | :---: | :---: | :--- |
| `heuristic_rush_lv4` | `0/16/0` | **0.0%** | `-8.71` | `70.6` | `0.57` | `ChaseAStar` (61.3%) |
| `heuristic_kite_lv4` | `0/16/0` | **0.0%** | `-2.48` | `297.1` | `0.41` | `ChaseAStar` (75.3%) |
| `trained_rl_player_lv4` | `2/14/0` | **12.5%** | `-5.68` | `236.2` | `0.39` | `ChaseAStar` (77.7%) |

### 4.1 보스 8종 액션 분포 (`trained_rl_player_lv4` 대전 기준)

```text
  IdleReposition  | ##-------------- |  13.5% (510)
  ChaseAStar      | ############---- |  77.7% (2938)
  MeleeSlam       | #--------------- |   3.8% (145)
  FireballRing    | ---------------- |   1.0% (37)
  AoeTelegraph    | ---------------- |   2.8% (106)
  ChargeDash      | ---------------- |   0.5% (18)
  SummonMinions   | ---------------- |   0.4% (14)
  EnrageRoar      | ---------------- |   0.3% (12)
```

## 5. [2단계] 상황별 반응성 프로브 (Counterfactual Probes)

동일한 기준 상태에서 **특정 관측 특징(투사체·장판·체력·거리·벽)만 변화**시켰을 때 정책 확률 분포가 얼마나 민감하게 반응하는지 검증합니다.

| 아레나 | 시나리오 | 변화 전 최우선 액션 | 변화 후 최우선 액션 | L1 정책 변화량 | 주요 액션 확률 변화 |
| :---: | :--- | :--- | :--- | :---: | :--- |
| `mindscape` | 투사체 정면 접근 반응 (proj_prox 0→0.95) | `CastSkill0` (28.5%) | `DashEvade` (31.3%) | ✅ `0.069` | `DashEvade` 26.7%→31.3% (+4.6%p), `RetreatKite` 4.7%→4.2% (-0.4%p), `IdleStrafe` 1.4%→1.1% (-0.3%p) |
| `mindscape` | 예고 장판 위험 구역 반응 (zone_in_danger 0→1) | `CastSkill0` (28.5%) | `DashEvade` (30.6%) | ✅ `0.086` | `DashEvade` 26.7%→30.6% (+3.9%p), `RetreatKite` 4.7%→4.2% (-0.4%p), `ChaseMelee` 0.4%→0.4% (-0.1%p) |
| `mindscape` | 저체력 회복/방어 반응 (self_hp 80%→18%) | `CastSkill0` (28.5%) | `DashEvade` (30.5%) | ✅ `0.058` | `CastSkill2` 7.8%→7.5% (-0.3%p), `DashEvade` 26.7%→30.5% (+3.8%p), `RetreatKite` 4.7%→5.0% (+0.3%p) |
| `mindscape` | 교전 거리 적응 (원거리 294px → 근접 35px) | `CastSkill1` (22.0%) | `DashEvade` (32.6%) | ✅ `0.353` | `MeleeSlash` 2.8%→5.6% (+2.8%p), `CastSkill0` 18.9%→27.1% (+8.1%p), `ChaseMelee` 17.4%→0.2% (-17.2%p) |
| `mindscape` | 벽/구석 인지 반응 (wall_N/S/W 1.0→0.05) | `CastSkill0` (28.5%) | `CastSkill1` (25.3%) | ✅ `0.079` | `ChaseMelee` 0.4%→1.2% (+0.7%p), `DashEvade` 26.7%→23.6% (-3.1%p), `RetreatKite` 4.7%→4.5% (-0.2%p) |
| `boss` | 보스 거리 적응 (원거리 234px → 근접 50px) | `AoeTelegraph` (33.4%) | `AoeTelegraph` (26.0%) | ✅ `0.103` | `MeleeSlam` 19.6%→20.6% (+1.0%p), `FireballRing` 9.2%→12.2% (+2.9%p), `ChargeDash` 9.9%→9.7% (-0.2%p) |
| `boss` | 보스 저체력 광폭화 인지 (hp 85%→42%, can_enrage=1) | `AoeTelegraph` (36.7%) | `EnrageRoar` (29.1%) | ✅ `0.188` | `EnrageRoar` 11.8%→29.1% (+17.3%p), `AoeTelegraph` 36.7%→23.1% (-13.6%p), `FireballRing` 10.1%→10.4% (+0.3%p) |

---

<details>
<summary>🤖 LLM / 자동화 파이프라인용 정규 JSON 데이터 (jangbaek_rl_eval_v1)</summary>

<!-- RL_EVAL_REPORT_JSON_BEGIN -->
```json
{
  "schema_version": "jangbaek_rl_eval_v1",
  "meta": {
    "generated_at": "2026-12-06 21:32:50",
    "git_commit": "2932fb9",
    "protocol": "jangbaek_rl_v1",
    "mirror_obs_dim": 30,
    "mirror_action_dim": 8,
    "boss_obs_dim": 24,
    "boss_action_dim": 8,
    "episodes_per_benchmark": 16,
    "parity_samples_per_model": 32,
    "elapsed_sec": 22.59
  },
  "verdict": "FAIL",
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
      "status": "WARN",
      "metric": "Champion 43.8% vs Random 0.0% (Δ+43.8%p, ret=-1.99)",
      "threshold": "Champion >= 60% and lift >= +35%p over Random"
    },
    {
      "id": "mindscape_action_diversity",
      "title": "심상 거울 자아 액션 다양성 (Mode Collapse 방지)",
      "status": "PASS",
      "metric": "norm_entropy=0.78, top=RetreatKite (41.4%)",
      "threshold": "dominant < 90% and norm_entropy >= 0.35"
    },
    {
      "id": "mindscape_selfplay_progression",
      "title": "심상 Self-Play 세대 진화 (Champion vs Stage 1)",
      "status": "PASS",
      "metric": "Champion win%=68.8% (W:8 L:2 D:6)",
      "threshold": "Champion vs Stage 1 >= 55%"
    },
    {
      "id": "boss_combat_competence",
      "title": "대도깨비 왕 쇠뿔 전투 수행력 (boss_dokkaebi_king)",
      "status": "FAIL",
      "metric": "vs_RL_Player(Lv4)=12.5%",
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
    "심상 거울 자아의 대 휴리스틱 승률이 목표치(60%) 미만입니다. `--mirror-steps`를 늘리거나 1단계 커리큘럼 비율을 높이세요."
  ],
  "cpp_parity": [
    {
      "model_file": "data/rl_models/boss_dokkaebi_king.json",
      "model_id": "dokkaebi_king_ingame_fun_ppo",
      "arena": "boss",
      "obs_dim": 24,
      "action_dim": 8,
      "training_episodes": 783,
      "elo_rating": 1400,
      "samples_tested": 32,
      "max_abs_logit_diff": 4e-07,
      "mean_abs_logit_diff": 0.0,
      "greedy_argmax_match_pct": 100.0,
      "cpp_mask_violations": 0,
      "ipc_avg_ms": 0.355,
      "status": "PASS"
    },
    {
      "model_file": "data/rl_models/mirror_policy.json",
      "model_id": "mirror_self_champion_ppo",
      "arena": "mindscape",
      "obs_dim": 30,
      "action_dim": 8,
      "training_episodes": 895,
      "elo_rating": 1916,
      "samples_tested": 32,
      "max_abs_logit_diff": 7e-07,
      "mean_abs_logit_diff": 1e-07,
      "greedy_argmax_match_pct": 100.0,
      "cpp_mask_violations": 0,
      "ipc_avg_ms": 0.341,
      "status": "PASS"
    },
    {
      "model_file": "data/rl_models/mirror_stage1.json",
      "model_id": "mirror_self_stage1_ppo",
      "arena": "mindscape",
      "obs_dim": 30,
      "action_dim": 8,
      "training_episodes": 154,
      "elo_rating": 1150,
      "samples_tested": 32,
      "max_abs_logit_diff": 2e-07,
      "mean_abs_logit_diff": 0.0,
      "greedy_argmax_match_pct": 100.0,
      "cpp_mask_violations": 0,
      "ipc_avg_ms": 0.378,
      "status": "PASS"
    },
    {
      "model_file": "data/rl_models/mirror_stage2.json",
      "model_id": "mirror_self_stage2_ppo",
      "arena": "mindscape",
      "obs_dim": 30,
      "action_dim": 8,
      "training_episodes": 354,
      "elo_rating": 1387,
      "samples_tested": 32,
      "max_abs_logit_diff": 3e-07,
      "mean_abs_logit_diff": 1e-07,
      "greedy_argmax_match_pct": 100.0,
      "cpp_mask_violations": 0,
      "ipc_avg_ms": 0.362,
      "status": "PASS"
    },
    {
      "model_file": "data/rl_models/mirror_stage3.json",
      "model_id": "mirror_self_stage3_ppo",
      "arena": "mindscape",
      "obs_dim": 30,
      "action_dim": 8,
      "training_episodes": 580,
      "elo_rating": 1694,
      "samples_tested": 32,
      "max_abs_logit_diff": 5e-07,
      "mean_abs_logit_diff": 1e-07,
      "greedy_argmax_match_pct": 100.0,
      "cpp_mask_violations": 0,
      "ipc_avg_ms": 0.346,
      "status": "PASS"
    },
    {
      "model_file": "data/rl_models/mirror_stage4.json",
      "model_id": "mirror_self_stage4_ppo",
      "arena": "mindscape",
      "obs_dim": 30,
      "action_dim": 8,
      "training_episodes": 744,
      "elo_rating": 1717,
      "samples_tested": 32,
      "max_abs_logit_diff": 7e-07,
      "mean_abs_logit_diff": 1e-07,
      "greedy_argmax_match_pct": 100.0,
      "cpp_mask_violations": 0,
      "ipc_avg_ms": 0.36,
      "status": "PASS"
    },
    {
      "model_file": "data/rl_models/mirror_stage5.json",
      "model_id": "mirror_self_stage5_ppo",
      "arena": "mindscape",
      "obs_dim": 30,
      "action_dim": 8,
      "training_episodes": 895,
      "elo_rating": 1916,
      "samples_tested": 32,
      "max_abs_logit_diff": 7e-07,
      "mean_abs_logit_diff": 1e-07,
      "greedy_argmax_match_pct": 100.0,
      "cpp_mask_violations": 0,
      "ipc_avg_ms": 0.366,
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
        "wins": 0,
        "losses": 16,
        "draws": 0,
        "win_rate_pct": 0.0,
        "mean_return": -11.293,
        "std_return": 0.661,
        "mean_steps": 40.6,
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
          "total_actions": 650,
          "entropy": 1.0062,
          "max_entropy": 2.0794,
          "normalized_entropy": 0.4839,
          "dominant_action": "ChaseMelee",
          "dominant_pct": 60.9,
          "mode_collapse": false,
          "distribution": {
            "IdleStrafe": {
              "count": 0,
              "pct": 0.0
            },
            "ChaseMelee": {
              "count": 396,
              "pct": 60.9
            },
            "MeleeSlash": {
              "count": 167,
              "pct": 25.7
            },
            "DashEvade": {
              "count": 65,
              "pct": 10.0
            },
            "CastSkill0": {
              "count": 2,
              "pct": 0.3
            },
            "CastSkill1": {
              "count": 20,
              "pct": 3.1
            },
            "CastSkill2": {
              "count": 0,
              "pct": 0.0
            },
            "RetreatKite": {
              "count": 0,
              "pct": 0.0
            }
          }
        },
        "name": "mirror_stage1",
        "elo_rating": 1150
      },
      {
        "episodes": 16,
        "wins": 7,
        "losses": 9,
        "draws": 0,
        "win_rate_pct": 43.8,
        "mean_return": -0.712,
        "std_return": 12.027,
        "mean_steps": 106.8,
        "mask_violations": 0,
        "loadout_win_rates": {
          "thunder_stomp+crimson_barrage+aegis_heal": 33.3,
          "tiger_claw_slash+crimson_barrage+aegis_heal": 50.0,
          "tiger_claw_slash+ember_bolt+dosa_wind_ward": 66.7,
          "whirlwind_slash+ember_bolt+aegis_heal": 33.3,
          "whirlwind_slash+sanctuary_nova+battle_rush": 33.3,
          "whirlwind_slash+thunder_stomp+dosa_wind_ward": 50.0
        },
        "action_stats": {
          "total_actions": 1709,
          "entropy": 1.7761,
          "max_entropy": 2.0794,
          "normalized_entropy": 0.8541,
          "dominant_action": "IdleStrafe",
          "dominant_pct": 31.2,
          "mode_collapse": false,
          "distribution": {
            "IdleStrafe": {
              "count": 533,
              "pct": 31.2
            },
            "ChaseMelee": {
              "count": 348,
              "pct": 20.4
            },
            "MeleeSlash": {
              "count": 266,
              "pct": 15.6
            },
            "DashEvade": {
              "count": 271,
              "pct": 15.9
            },
            "CastSkill0": {
              "count": 57,
              "pct": 3.3
            },
            "CastSkill1": {
              "count": 51,
              "pct": 3.0
            },
            "CastSkill2": {
              "count": 32,
              "pct": 1.9
            },
            "RetreatKite": {
              "count": 151,
              "pct": 8.8
            }
          }
        },
        "name": "mirror_stage2",
        "elo_rating": 1387
      },
      {
        "episodes": 16,
        "wins": 4,
        "losses": 12,
        "draws": 0,
        "win_rate_pct": 25.0,
        "mean_return": -5.928,
        "std_return": 10.737,
        "mean_steps": 148.6,
        "mask_violations": 0,
        "loadout_win_rates": {
          "thunder_stomp+crimson_barrage+aegis_heal": 0.0,
          "tiger_claw_slash+crimson_barrage+aegis_heal": 100.0,
          "tiger_claw_slash+ember_bolt+dosa_wind_ward": 33.3,
          "whirlwind_slash+ember_bolt+aegis_heal": 0.0,
          "whirlwind_slash+sanctuary_nova+battle_rush": 0.0,
          "whirlwind_slash+thunder_stomp+dosa_wind_ward": 50.0
        },
        "action_stats": {
          "total_actions": 2378,
          "entropy": 1.5701,
          "max_entropy": 2.0794,
          "normalized_entropy": 0.7551,
          "dominant_action": "RetreatKite",
          "dominant_pct": 41.7,
          "mode_collapse": false,
          "distribution": {
            "IdleStrafe": {
              "count": 26,
              "pct": 1.1
            },
            "ChaseMelee": {
              "count": 411,
              "pct": 17.3
            },
            "MeleeSlash": {
              "count": 376,
              "pct": 15.8
            },
            "DashEvade": {
              "count": 406,
              "pct": 17.1
            },
            "CastSkill0": {
              "count": 80,
              "pct": 3.4
            },
            "CastSkill1": {
              "count": 55,
              "pct": 2.3
            },
            "CastSkill2": {
              "count": 32,
              "pct": 1.3
            },
            "RetreatKite": {
              "count": 992,
              "pct": 41.7
            }
          }
        },
        "name": "mirror_stage3",
        "elo_rating": 1694
      },
      {
        "episodes": 16,
        "wins": 6,
        "losses": 10,
        "draws": 0,
        "win_rate_pct": 37.5,
        "mean_return": -3.609,
        "std_return": 11.803,
        "mean_steps": 133.6,
        "mask_violations": 0,
        "loadout_win_rates": {
          "thunder_stomp+crimson_barrage+aegis_heal": 0.0,
          "tiger_claw_slash+crimson_barrage+aegis_heal": 50.0,
          "tiger_claw_slash+ember_bolt+dosa_wind_ward": 100.0,
          "whirlwind_slash+ember_bolt+aegis_heal": 33.3,
          "whirlwind_slash+sanctuary_nova+battle_rush": 33.3,
          "whirlwind_slash+thunder_stomp+dosa_wind_ward": 0.0
        },
        "action_stats": {
          "total_actions": 2137,
          "entropy": 1.6208,
          "max_entropy": 2.0794,
          "normalized_entropy": 0.7795,
          "dominant_action": "RetreatKite",
          "dominant_pct": 32.9,
          "mode_collapse": false,
          "distribution": {
            "IdleStrafe": {
              "count": 12,
              "pct": 0.6
            },
            "ChaseMelee": {
              "count": 507,
              "pct": 23.7
            },
            "MeleeSlash": {
              "count": 396,
              "pct": 18.5
            },
            "DashEvade": {
              "count": 358,
              "pct": 16.8
            },
            "CastSkill0": {
              "count": 71,
              "pct": 3.3
            },
            "CastSkill1": {
              "count": 56,
              "pct": 2.6
            },
            "CastSkill2": {
              "count": 33,
              "pct": 1.5
            },
            "RetreatKite": {
              "count": 704,
              "pct": 32.9
            }
          }
        },
        "name": "mirror_stage4",
        "elo_rating": 1717
      },
      {
        "episodes": 16,
        "wins": 7,
        "losses": 9,
        "draws": 0,
        "win_rate_pct": 43.8,
        "mean_return": -1.994,
        "std_return": 12.127,
        "mean_steps": 170.1,
        "mask_violations": 0,
        "loadout_win_rates": {
          "thunder_stomp+crimson_barrage+aegis_heal": 66.7,
          "tiger_claw_slash+crimson_barrage+aegis_heal": 0.0,
          "tiger_claw_slash+ember_bolt+dosa_wind_ward": 66.7,
          "whirlwind_slash+ember_bolt+aegis_heal": 33.3,
          "whirlwind_slash+sanctuary_nova+battle_rush": 33.3,
          "whirlwind_slash+thunder_stomp+dosa_wind_ward": 50.0
        },
        "action_stats": {
          "total_actions": 2722,
          "entropy": 1.6266,
          "max_entropy": 2.0794,
          "normalized_entropy": 0.7822,
          "dominant_action": "RetreatKite",
          "dominant_pct": 41.4,
          "mode_collapse": false,
          "distribution": {
            "IdleStrafe": {
              "count": 126,
              "pct": 4.6
            },
            "ChaseMelee": {
              "count": 472,
              "pct": 17.3
            },
            "MeleeSlash": {
              "count": 353,
              "pct": 13.0
            },
            "DashEvade": {
              "count": 463,
              "pct": 17.0
            },
            "CastSkill0": {
              "count": 88,
              "pct": 3.2
            },
            "CastSkill1": {
              "count": 56,
              "pct": 2.1
            },
            "CastSkill2": {
              "count": 37,
              "pct": 1.4
            },
            "RetreatKite": {
              "count": 1127,
              "pct": 41.4
            }
          }
        },
        "name": "mirror_stage5",
        "elo_rating": 1916
      },
      {
        "episodes": 16,
        "wins": 7,
        "losses": 9,
        "draws": 0,
        "win_rate_pct": 43.8,
        "mean_return": -1.994,
        "std_return": 12.127,
        "mean_steps": 170.1,
        "mask_violations": 0,
        "loadout_win_rates": {
          "thunder_stomp+crimson_barrage+aegis_heal": 66.7,
          "tiger_claw_slash+crimson_barrage+aegis_heal": 0.0,
          "tiger_claw_slash+ember_bolt+dosa_wind_ward": 66.7,
          "whirlwind_slash+ember_bolt+aegis_heal": 33.3,
          "whirlwind_slash+sanctuary_nova+battle_rush": 33.3,
          "whirlwind_slash+thunder_stomp+dosa_wind_ward": 50.0
        },
        "action_stats": {
          "total_actions": 2722,
          "entropy": 1.6266,
          "max_entropy": 2.0794,
          "normalized_entropy": 0.7822,
          "dominant_action": "RetreatKite",
          "dominant_pct": 41.4,
          "mode_collapse": false,
          "distribution": {
            "IdleStrafe": {
              "count": 126,
              "pct": 4.6
            },
            "ChaseMelee": {
              "count": 472,
              "pct": 17.3
            },
            "MeleeSlash": {
              "count": 353,
              "pct": 13.0
            },
            "DashEvade": {
              "count": 463,
              "pct": 17.0
            },
            "CastSkill0": {
              "count": 88,
              "pct": 3.2
            },
            "CastSkill1": {
              "count": 56,
              "pct": 2.1
            },
            "CastSkill2": {
              "count": 37,
              "pct": 1.4
            },
            "RetreatKite": {
              "count": 1127,
              "pct": 41.4
            }
          }
        },
        "name": "mirror_policy",
        "elo_rating": 1916
      },
      {
        "episodes": 16,
        "wins": 10,
        "losses": 4,
        "draws": 2,
        "win_rate_pct": 68.8,
        "mean_return": 2.13,
        "std_return": 4.702,
        "mean_steps": 333.4,
        "mask_violations": 0,
        "loadout_win_rates": {
          "thunder_stomp+crimson_barrage+aegis_heal": 100.0,
          "tiger_claw_slash+crimson_barrage+aegis_heal": 100.0,
          "tiger_claw_slash+ember_bolt+dosa_wind_ward": 100.0,
          "whirlwind_slash+ember_bolt+aegis_heal": 33.3,
          "whirlwind_slash+sanctuary_nova+battle_rush": 66.7,
          "whirlwind_slash+thunder_stomp+dosa_wind_ward": 0.0
        },
        "action_stats": {
          "total_actions": 5335,
          "entropy": 1.131,
          "max_entropy": 2.0794,
          "normalized_entropy": 0.5439,
          "dominant_action": "ChaseMelee",
          "dominant_pct": 62.3,
          "mode_collapse": false,
          "distribution": {
            "IdleStrafe": {
              "count": 30,
              "pct": 0.6
            },
            "ChaseMelee": {
              "count": 3322,
              "pct": 62.3
            },
            "MeleeSlash": {
              "count": 34,
              "pct": 0.6
            },
            "DashEvade": {
              "count": 1024,
              "pct": 19.2
            },
            "CastSkill0": {
              "count": 119,
              "pct": 2.2
            },
            "CastSkill1": {
              "count": 83,
              "pct": 1.6
            },
            "CastSkill2": {
              "count": 57,
              "pct": 1.1
            },
            "RetreatKite": {
              "count": 666,
              "pct": 12.5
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
        "wins": 8,
        "losses": 2,
        "draws": 6,
        "win_rate_pct": 68.8,
        "mean_return": 2.98,
        "std_return": 5.364,
        "mean_steps": 330.6,
        "mask_violations": 0,
        "loadout_win_rates": {
          "thunder_stomp+crimson_barrage+aegis_heal": 66.7,
          "tiger_claw_slash+crimson_barrage+aegis_heal": 75.0,
          "tiger_claw_slash+ember_bolt+dosa_wind_ward": 100.0,
          "whirlwind_slash+ember_bolt+aegis_heal": 33.3,
          "whirlwind_slash+sanctuary_nova+battle_rush": 50.0,
          "whirlwind_slash+thunder_stomp+dosa_wind_ward": 100.0
        },
        "action_stats": {
          "total_actions": 5289,
          "entropy": 1.1823,
          "max_entropy": 2.0794,
          "normalized_entropy": 0.5686,
          "dominant_action": "ChaseMelee",
          "dominant_pct": 60.4,
          "mode_collapse": false,
          "distribution": {
            "IdleStrafe": {
              "count": 15,
              "pct": 0.3
            },
            "ChaseMelee": {
              "count": 3192,
              "pct": 60.4
            },
            "MeleeSlash": {
              "count": 78,
              "pct": 1.5
            },
            "DashEvade": {
              "count": 1001,
              "pct": 18.9
            },
            "CastSkill0": {
              "count": 145,
              "pct": 2.7
            },
            "CastSkill1": {
              "count": 84,
              "pct": 1.6
            },
            "CastSkill2": {
              "count": 56,
              "pct": 1.1
            },
            "RetreatKite": {
              "count": 718,
              "pct": 13.6
            }
          }
        },
        "matchup": "mirror_policy vs mirror_stage1"
      },
      {
        "episodes": 16,
        "wins": 4,
        "losses": 2,
        "draws": 10,
        "win_rate_pct": 56.2,
        "mean_return": 0.725,
        "std_return": 1.739,
        "mean_steps": 340.0,
        "mask_violations": 0,
        "loadout_win_rates": {
          "thunder_stomp+crimson_barrage+aegis_heal": 33.3,
          "tiger_claw_slash+crimson_barrage+aegis_heal": 50.0,
          "tiger_claw_slash+ember_bolt+dosa_wind_ward": 83.3,
          "whirlwind_slash+ember_bolt+aegis_heal": 50.0,
          "whirlwind_slash+sanctuary_nova+battle_rush": 50.0,
          "whirlwind_slash+thunder_stomp+dosa_wind_ward": 75.0
        },
        "action_stats": {
          "total_actions": 5440,
          "entropy": 1.1547,
          "max_entropy": 2.0794,
          "normalized_entropy": 0.5553,
          "dominant_action": "ChaseMelee",
          "dominant_pct": 61.1,
          "mode_collapse": false,
          "distribution": {
            "IdleStrafe": {
              "count": 12,
              "pct": 0.2
            },
            "ChaseMelee": {
              "count": 3323,
              "pct": 61.1
            },
            "MeleeSlash": {
              "count": 55,
              "pct": 1.0
            },
            "DashEvade": {
              "count": 1037,
              "pct": 19.1
            },
            "CastSkill0": {
              "count": 153,
              "pct": 2.8
            },
            "CastSkill1": {
              "count": 84,
              "pct": 1.5
            },
            "CastSkill2": {
              "count": 52,
              "pct": 1.0
            },
            "RetreatKite": {
              "count": 724,
              "pct": 13.3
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
        "mean_return": -8.713,
        "std_return": 0.758,
        "mean_steps": 70.6,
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
          "total_actions": 1129,
          "entropy": 1.18,
          "max_entropy": 2.0794,
          "normalized_entropy": 0.5675,
          "dominant_action": "ChaseAStar",
          "dominant_pct": 61.3,
          "mode_collapse": false,
          "distribution": {
            "IdleReposition": {
              "count": 214,
              "pct": 19.0
            },
            "ChaseAStar": {
              "count": 692,
              "pct": 61.3
            },
            "MeleeSlam": {
              "count": 137,
              "pct": 12.1
            },
            "FireballRing": {
              "count": 18,
              "pct": 1.6
            },
            "AoeTelegraph": {
              "count": 34,
              "pct": 3.0
            },
            "ChargeDash": {
              "count": 9,
              "pct": 0.8
            },
            "SummonMinions": {
              "count": 9,
              "pct": 0.8
            },
            "EnrageRoar": {
              "count": 16,
              "pct": 1.4
            }
          }
        },
        "opponent": "heuristic_rush_lv4"
      },
      {
        "episodes": 16,
        "wins": 0,
        "losses": 16,
        "draws": 0,
        "win_rate_pct": 0.0,
        "mean_return": -2.485,
        "std_return": 5.506,
        "mean_steps": 297.1,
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
          "total_actions": 4754,
          "entropy": 0.8482,
          "max_entropy": 2.0794,
          "normalized_entropy": 0.4079,
          "dominant_action": "ChaseAStar",
          "dominant_pct": 75.3,
          "mode_collapse": false,
          "distribution": {
            "IdleReposition": {
              "count": 758,
              "pct": 15.9
            },
            "ChaseAStar": {
              "count": 3579,
              "pct": 75.3
            },
            "MeleeSlam": {
              "count": 139,
              "pct": 2.9
            },
            "FireballRing": {
              "count": 82,
              "pct": 1.7
            },
            "AoeTelegraph": {
              "count": 141,
              "pct": 3.0
            },
            "ChargeDash": {
              "count": 15,
              "pct": 0.3
            },
            "SummonMinions": {
              "count": 24,
              "pct": 0.5
            },
            "EnrageRoar": {
              "count": 16,
              "pct": 0.3
            }
          }
        },
        "opponent": "heuristic_kite_lv4"
      },
      {
        "episodes": 16,
        "wins": 2,
        "losses": 14,
        "draws": 0,
        "win_rate_pct": 12.5,
        "mean_return": -5.68,
        "std_return": 6.51,
        "mean_steps": 236.2,
        "mask_violations": 0,
        "loadout_win_rates": {
          "thunder_stomp+crimson_barrage+aegis_heal": 0.0,
          "tiger_claw_slash+crimson_barrage+aegis_heal": 0.0,
          "tiger_claw_slash+ember_bolt+dosa_wind_ward": 33.3,
          "whirlwind_slash+ember_bolt+aegis_heal": 33.3,
          "whirlwind_slash+sanctuary_nova+battle_rush": 0.0,
          "whirlwind_slash+thunder_stomp+dosa_wind_ward": 0.0
        },
        "action_stats": {
          "total_actions": 3780,
          "entropy": 0.8012,
          "max_entropy": 2.0794,
          "normalized_entropy": 0.3853,
          "dominant_action": "ChaseAStar",
          "dominant_pct": 77.7,
          "mode_collapse": false,
          "distribution": {
            "IdleReposition": {
              "count": 510,
              "pct": 13.5
            },
            "ChaseAStar": {
              "count": 2938,
              "pct": 77.7
            },
            "MeleeSlam": {
              "count": 145,
              "pct": 3.8
            },
            "FireballRing": {
              "count": 37,
              "pct": 1.0
            },
            "AoeTelegraph": {
              "count": 106,
              "pct": 2.8
            },
            "ChargeDash": {
              "count": 18,
              "pct": 0.5
            },
            "SummonMinions": {
              "count": 14,
              "pct": 0.4
            },
            "EnrageRoar": {
              "count": 12,
              "pct": 0.3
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
      "before_top_action": "CastSkill0",
      "before_top_pct": 28.5,
      "after_top_action": "DashEvade",
      "after_top_pct": 31.3,
      "l1_policy_shift": 0.0688,
      "responsive": true,
      "watch_actions": {
        "DashEvade": {
          "before_pct": 26.7,
          "after_pct": 31.3,
          "delta_pct": 4.6
        },
        "RetreatKite": {
          "before_pct": 4.7,
          "after_pct": 4.2,
          "delta_pct": -0.4
        },
        "IdleStrafe": {
          "before_pct": 1.4,
          "after_pct": 1.1,
          "delta_pct": -0.3
        }
      }
    },
    {
      "id": "mirror_telegraph_danger",
      "arena": "mindscape",
      "title": "예고 장판 위험 구역 반응 (zone_in_danger 0→1)",
      "before_top_action": "CastSkill0",
      "before_top_pct": 28.5,
      "after_top_action": "DashEvade",
      "after_top_pct": 30.6,
      "l1_policy_shift": 0.0858,
      "responsive": true,
      "watch_actions": {
        "DashEvade": {
          "before_pct": 26.7,
          "after_pct": 30.6,
          "delta_pct": 3.9
        },
        "RetreatKite": {
          "before_pct": 4.7,
          "after_pct": 4.2,
          "delta_pct": -0.4
        },
        "ChaseMelee": {
          "before_pct": 0.4,
          "after_pct": 0.4,
          "delta_pct": -0.1
        }
      }
    },
    {
      "id": "mirror_low_hp_recovery",
      "arena": "mindscape",
      "title": "저체력 회복/방어 반응 (self_hp 80%→18%)",
      "before_top_action": "CastSkill0",
      "before_top_pct": 28.5,
      "after_top_action": "DashEvade",
      "after_top_pct": 30.5,
      "l1_policy_shift": 0.0583,
      "responsive": true,
      "watch_actions": {
        "CastSkill2": {
          "before_pct": 7.8,
          "after_pct": 7.5,
          "delta_pct": -0.3
        },
        "DashEvade": {
          "before_pct": 26.7,
          "after_pct": 30.5,
          "delta_pct": 3.8
        },
        "RetreatKite": {
          "before_pct": 4.7,
          "after_pct": 5.0,
          "delta_pct": 0.3
        }
      }
    },
    {
      "id": "mirror_range_adaptation",
      "arena": "mindscape",
      "title": "교전 거리 적응 (원거리 294px → 근접 35px)",
      "before_top_action": "CastSkill1",
      "before_top_pct": 22.0,
      "after_top_action": "DashEvade",
      "after_top_pct": 32.6,
      "l1_policy_shift": 0.3532,
      "responsive": true,
      "watch_actions": {
        "MeleeSlash": {
          "before_pct": 2.8,
          "after_pct": 5.6,
          "delta_pct": 2.8
        },
        "CastSkill0": {
          "before_pct": 18.9,
          "after_pct": 27.1,
          "delta_pct": 8.1
        },
        "ChaseMelee": {
          "before_pct": 17.4,
          "after_pct": 0.2,
          "delta_pct": -17.2
        }
      }
    },
    {
      "id": "mirror_wall_awareness",
      "arena": "mindscape",
      "title": "벽/구석 인지 반응 (wall_N/S/W 1.0→0.05)",
      "before_top_action": "CastSkill0",
      "before_top_pct": 28.5,
      "after_top_action": "CastSkill1",
      "after_top_pct": 25.3,
      "l1_policy_shift": 0.0792,
      "responsive": true,
      "watch_actions": {
        "ChaseMelee": {
          "before_pct": 0.4,
          "after_pct": 1.2,
          "delta_pct": 0.7
        },
        "DashEvade": {
          "before_pct": 26.7,
          "after_pct": 23.6,
          "delta_pct": -3.1
        },
        "RetreatKite": {
          "before_pct": 4.7,
          "after_pct": 4.5,
          "delta_pct": -0.2
        }
      }
    },
    {
      "id": "boss_range_adaptation",
      "arena": "boss",
      "title": "보스 거리 적응 (원거리 234px → 근접 50px)",
      "before_top_action": "AoeTelegraph",
      "before_top_pct": 33.4,
      "after_top_action": "AoeTelegraph",
      "after_top_pct": 26.0,
      "l1_policy_shift": 0.103,
      "responsive": true,
      "watch_actions": {
        "MeleeSlam": {
          "before_pct": 19.6,
          "after_pct": 20.6,
          "delta_pct": 1.0
        },
        "FireballRing": {
          "before_pct": 9.2,
          "after_pct": 12.2,
          "delta_pct": 2.9
        },
        "ChargeDash": {
          "before_pct": 9.9,
          "after_pct": 9.7,
          "delta_pct": -0.2
        }
      }
    },
    {
      "id": "boss_enrage_readiness",
      "arena": "boss",
      "title": "보스 저체력 광폭화 인지 (hp 85%→42%, can_enrage=1)",
      "before_top_action": "AoeTelegraph",
      "before_top_pct": 36.7,
      "after_top_action": "EnrageRoar",
      "after_top_pct": 29.1,
      "l1_policy_shift": 0.1882,
      "responsive": true,
      "watch_actions": {
        "EnrageRoar": {
          "before_pct": 11.8,
          "after_pct": 29.1,
          "delta_pct": 17.3
        },
        "AoeTelegraph": {
          "before_pct": 36.7,
          "after_pct": 23.1,
          "delta_pct": -13.6
        },
        "FireballRing": {
          "before_pct": 10.1,
          "after_pct": 10.4,
          "delta_pct": 0.3
        }
      }
    }
  ]
}
```
<!-- RL_EVAL_REPORT_JSON_END -->

</details>
