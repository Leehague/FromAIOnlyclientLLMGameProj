# 장백비록 RL 정책 종합 평가 & C++ 추론 정합성 리포트

> **종합 판정**: **⚠️ WARN** | **생성 시각**: `2026-12-07 13:16:59` | **Git HEAD**: `f9da716` | **관측 규격**: `Mindscape 30d→8a`, `Boss 24d→8a`

이 문서는 **사람과 LLM이 동일한 단일 파일로 평가 결과를 즉시 파악**할 수 있도록 설계되었습니다. 상단은 시각화 표·ASCII 분포·진단 요약을 제공하며, 하단 `<details>` 블록에 LLM/CI용 정규 JSON 스냅샷(`jangbaek_rl_eval_v1`)을 포함합니다.

## 1. 종합 검증 체크리스트 및 진단 권고

| 상태 | 항목 | 측정 결과 | 통과 기준 |
| :---: | :--- | :--- | :--- |
| ✅ PASS | Python(PyTorch) ↔ C++ RLPolicyModel 수치·마스킹 일치성 | `max_diff=1.00e-06, mask_violations=0 (7 models)` | max_diff < 1e-4, argmax 100%, violations == 0 |
| ⚠️ WARN | 심상 거울 자아 챔피언 승률 (vs C++ 전술 휴리스틱) | `Champion 50.0% vs Random 0.0% (Δ+50.0%p, ret=-3.01)` | Champion >= 60% and lift >= +35%p over Random |
| ✅ PASS | 심상 거울 자아 액션 다양성 (Mode Collapse 방지) | `norm_entropy=0.81, top=RetreatKite (35.7%)` | dominant < 90% and norm_entropy >= 0.35 |
| ✅ PASS | 심상 Self-Play 세대 진화 (Champion vs Stage 1) | `Champion win%=65.6% (W:7 L:2 D:7)` | Champion vs Stage 1 >= 55% |
| ✅ PASS | 대도깨비 왕 쇠뿔 전투 수행력 (boss_dokkaebi_king) | `vs_Rush(Lv9)=0.0%, vs_Kite(Lv9)=59.4%, vs_RL(Lv9)=25.0%` | 최소 1개 기준선 이상 승률 >= 45% |
| ✅ PASS | 확장 관측 특징(투사체·장판·체력·거리·벽) 반응성 프로브 | `7/7 프로브에서 유의미한 정책 변화 (L1 >= 0.03)` | >= 5/7 프로브 반응 |

### 핵심 해석 및 다음 조치 권고
- 심상 거울 자아의 대 휴리스틱 승률이 목표치(60%) 미만입니다. `--mirror-steps`를 늘리거나 1단계 커리큘럼 비율을 높이세요.
- 대도깨비 왕은 RL 플레이어 상대로는 강하지만 근접 맞딜형 휴리스틱 상대로는 승률이 낮습니다. 휴리스틱 상대 비중을 높이거나 근접 강타(`MeleeSlam`)·돌진(`ChargeDash`) 적중 보상을 강화하면 균형 잡힌 보스 AI가 됩니다.

## 2. [3단계] Python(PyTorch) ↔ 실제 C++ `RLPolicyModel` 추론 정합성

`JangbaekRPG.exe --rl-env`의 `infer` IPC 명령으로 실제 컴파일된 C++ MLP 추론기와 PyTorch 출력 로짓·마스킹 Argmax를 직접 대조한 결과입니다.

| 모델 파일 | 아레나 | 차원 | 검증 샘플 | 최대 로짓 오차 | Argmax 일치율 | 마스킹 위반 | 판정 |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: | :---: |
| `data/rl_models/boss_dokkaebi_king.json` | `boss` | `24d→8a` | 32 | `4.00e-07` | `100.0%` | `0` | ✅ PASS |
| `data/rl_models/mirror_policy.json` | `mindscape` | `30d→8a` | 32 | `1.00e-06` | `100.0%` | `0` | ✅ PASS |
| `data/rl_models/mirror_stage1.json` | `mindscape` | `30d→8a` | 32 | `5.00e-07` | `100.0%` | `0` | ✅ PASS |
| `data/rl_models/mirror_stage2.json` | `mindscape` | `30d→8a` | 32 | `6.00e-07` | `100.0%` | `0` | ✅ PASS |
| `data/rl_models/mirror_stage3.json` | `mindscape` | `30d→8a` | 32 | `3.00e-07` | `100.0%` | `0` | ✅ PASS |
| `data/rl_models/mirror_stage4.json` | `mindscape` | `30d→8a` | 32 | `6.00e-07` | `100.0%` | `0` | ✅ PASS |
| `data/rl_models/mirror_stage5.json` | `mindscape` | `30d→8a` | 32 | `7.00e-07` | `100.0%` | `0` | ✅ PASS |

## 3. [2단계] 심상 거울 자아 (`mindscape`) 성능 및 행동 분포

### 3.1 단계별 성장 곡선 (vs C++ 전술 휴리스틱)

| 정책 | Elo (메타) | 승/패/무 | 승률 | 평균 리턴 | 평균 스텝 | 정규화 엔트로피 | 최다 액션 |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: | :--- |
| `random_baseline` | - | `0/16/0` | **0.0%** | `-12.49` | `60.1` | `0.88` | `RetreatKite` (23.3%) |
| `mirror_stage1` | 1277 | `6/10/0` | **37.5%** | `-5.07` | `145.6` | `0.78` | `RetreatKite` (43.7%) |
| `mirror_stage2` | 1561 | `4/11/1` | **28.1%** | `-7.80` | `181.6` | `0.77` | `RetreatKite` (40.0%) |
| `mirror_stage3` | 1621 | `9/7/0` | **56.2%** | `-1.39` | `185.2` | `0.83` | `IdleStrafe` (29.8%) |
| `mirror_stage4` | 1761 | `9/7/0` | **56.2%** | `-1.07` | `174.4` | `0.79` | `RetreatKite` (37.1%) |
| `mirror_stage5` | 1908 | `8/8/0` | **50.0%** | `-3.01` | `171.2` | `0.81` | `RetreatKite` (35.7%) |
| `mirror_policy` | 1908 | `8/8/0` | **50.0%** | `-3.01` | `171.2` | `0.81` | `RetreatKite` (35.7%) |
| `mirror_policy_vs_kite` | 1908 | `8/6/2` | **56.2%** | `-5.22` | `322.2` | `0.65` | `ChaseMelee` (55.0%) |

### 3.2 Self-Play 세대 간 대결 (Champion vs 초기 세대)

| 매치업 | 승/패/무 | Champion 승률 | 평균 리턴 | 평균 스텝 |
| :--- | :---: | :---: | :---: | :---: |
| `mirror_policy vs mirror_stage1` | `7/2/7` | **65.6%** | `-4.91` | `332.8` |
| `mirror_policy vs mirror_stage3` | `5/2/9` | **59.4%** | `-6.73` | `340.0` |

### 3.3 심상 챔피언 (`mirror_policy.json`) 8종 액션 분포

```text
  IdleStrafe    | #--------------- |   5.8% (158)
  ChaseMelee    | ##-------------- |  12.1% (332)
  MeleeSlash    | ####------------ |  22.2% (609)
  DashEvade     | ###------------- |  17.4% (477)
  CastSkill0    | #--------------- |   3.3% (90)
  CastSkill1    | ---------------- |   2.1% (57)
  CastSkill2    | ---------------- |   1.4% (38)
  RetreatKite   | ######---------- |  35.7% (978)
```

## 4. [2단계] 대도깨비 왕 쇠뿔 (`boss_dokkaebi_king.json`) 평가

| 상대 플레이어 | 승/패/무 | 보스 승률 | 평균 리턴 | 평균 스텝 | 정규화 엔트로피 | 최다 액션 |
| :--- | :---: | :---: | :---: | :---: | :---: | :--- |
| `heuristic_rush` | `0/16/0` | **0.0%** | `-6.32` | `101.6` | `0.69` | `IdleReposition` (39.6%) |
| `heuristic_kite` | `9/6/1` | **59.4%** | `+8.99` | `259.6` | `0.49` | `ChaseAStar` (72.8%) |
| `trained_rl_player` | `4/12/0` | **25.0%** | `-1.63` | `326.1` | `0.36` | `ChaseAStar` (82.0%) |

### 4.1 보스 8종 액션 분포 (`trained_rl_player` 대전 기준)

```text
  IdleReposition  | #--------------- |   6.7% (350)
  ChaseAStar      | #############--- |  82.0% (4281)
  MeleeSlam       | #--------------- |   3.4% (180)
  FireballRing    | #--------------- |   3.2% (168)
  AoeTelegraph    | ---------------- |   2.8% (145)
  ChargeDash      | ---------------- |   0.4% (23)
  SummonMinions   | ---------------- |   1.2% (62)
  EnrageRoar      | ---------------- |   0.2% (9)
```

## 5. [2단계] 상황별 반응성 프로브 (Counterfactual Probes)

동일한 기준 상태에서 **특정 관측 특징(투사체·장판·체력·거리·벽)만 변화**시켰을 때 정책 확률 분포가 얼마나 민감하게 반응하는지 검증합니다.

| 아레나 | 시나리오 | 변화 전 최우선 액션 | 변화 후 최우선 액션 | L1 정책 변화량 | 주요 액션 확률 변화 |
| :---: | :--- | :--- | :--- | :---: | :--- |
| `mindscape` | 투사체 정면 접근 반응 (proj_prox 0→0.95) | `DashEvade` (26.5%) | `DashEvade` (41.0%) | ✅ `0.163` | `DashEvade` 26.5%→41.0% (+14.5%p), `RetreatKite` 5.9%→4.0% (-1.8%p), `IdleStrafe` 5.0%→3.6% (-1.4%p) |
| `mindscape` | 예고 장판 위험 구역 반응 (zone_in_danger 0→1) | `DashEvade` (26.5%) | `DashEvade` (35.2%) | ✅ `0.154` | `DashEvade` 26.5%→35.2% (+8.7%p), `RetreatKite` 5.9%→4.0% (-1.9%p), `ChaseMelee` 5.4%→0.8% (-4.5%p) |
| `mindscape` | 저체력 회복/방어 반응 (self_hp 80%→18%) | `DashEvade` (26.5%) | `DashEvade` (29.7%) | ✅ `0.103` | `CastSkill2` 12.4%→15.0% (+2.7%p), `DashEvade` 26.5%→29.7% (+3.2%p), `RetreatKite` 5.9%→4.4% (-1.4%p) |
| `mindscape` | 교전 거리 적응 (원거리 294px → 근접 35px) | `ChaseMelee` (61.5%) | `DashEvade` (37.2%) | ✅ `0.695` | `MeleeSlash` 1.4%→8.0% (+6.6%p), `CastSkill0` 6.7%→21.7% (+15.0%p), `ChaseMelee` 61.5%→1.2% (-60.3%p) |
| `mindscape` | 벽/구석 인지 반응 (wall_N/S/W 1.0→0.05) | `DashEvade` (26.5%) | `DashEvade` (28.8%) | ✅ `0.112` | `ChaseMelee` 5.4%→9.0% (+3.6%p), `DashEvade` 26.5%→28.8% (+2.2%p), `RetreatKite` 5.9%→11.0% (+5.1%p) |
| `boss` | 보스 거리 적응 (원거리 234px → 근접 50px) | `SummonMinions` (21.2%) | `MeleeSlam` (24.9%) | ✅ `0.100` | `MeleeSlam` 16.1%→24.9% (+8.8%p), `FireballRing` 12.1%→10.4% (-1.7%p), `ChargeDash` 14.5%→12.7% (-1.7%p) |
| `boss` | 보스 저체력 광폭화 인지 (hp 85%→42%, can_enrage=1) | `SummonMinions` (22.5%) | `EnrageRoar` (19.2%) | ✅ `0.159` | `EnrageRoar` 11.1%→19.2% (+8.1%p), `AoeTelegraph` 14.4%→11.5% (-3.0%p), `FireballRing` 12.9%→14.2% (+1.3%p) |

---

<details>
<summary>🤖 LLM / 자동화 파이프라인용 정규 JSON 데이터 (jangbaek_rl_eval_v1)</summary>

<!-- RL_EVAL_REPORT_JSON_BEGIN -->
```json
{
  "schema_version": "jangbaek_rl_eval_v1",
  "meta": {
    "generated_at": "2026-12-07 13:16:59",
    "git_commit": "f9da716",
    "protocol": "jangbaek_rl_v1",
    "mirror_obs_dim": 30,
    "mirror_action_dim": 8,
    "boss_obs_dim": 24,
    "boss_action_dim": 8,
    "episodes_per_benchmark": 16,
    "parity_samples_per_model": 32,
    "elapsed_sec": 25.6
  },
  "verdict": "WARN",
  "checks": [
    {
      "id": "cpp_inference_parity",
      "title": "Python(PyTorch) ↔ C++ RLPolicyModel 수치·마스킹 일치성",
      "status": "PASS",
      "metric": "max_diff=1.00e-06, mask_violations=0 (7 models)",
      "threshold": "max_diff < 1e-4, argmax 100%, violations == 0"
    },
    {
      "id": "mindscape_champion_strength",
      "title": "심상 거울 자아 챔피언 승률 (vs C++ 전술 휴리스틱)",
      "status": "WARN",
      "metric": "Champion 50.0% vs Random 0.0% (Δ+50.0%p, ret=-3.01)",
      "threshold": "Champion >= 60% and lift >= +35%p over Random"
    },
    {
      "id": "mindscape_action_diversity",
      "title": "심상 거울 자아 액션 다양성 (Mode Collapse 방지)",
      "status": "PASS",
      "metric": "norm_entropy=0.81, top=RetreatKite (35.7%)",
      "threshold": "dominant < 90% and norm_entropy >= 0.35"
    },
    {
      "id": "mindscape_selfplay_progression",
      "title": "심상 Self-Play 세대 진화 (Champion vs Stage 1)",
      "status": "PASS",
      "metric": "Champion win%=65.6% (W:7 L:2 D:7)",
      "threshold": "Champion vs Stage 1 >= 55%"
    },
    {
      "id": "boss_combat_competence",
      "title": "대도깨비 왕 쇠뿔 전투 수행력 (boss_dokkaebi_king)",
      "status": "PASS",
      "metric": "vs_Rush(Lv9)=0.0%, vs_Kite(Lv9)=59.4%, vs_RL(Lv9)=25.0%",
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
    "심상 거울 자아의 대 휴리스틱 승률이 목표치(60%) 미만입니다. `--mirror-steps`를 늘리거나 1단계 커리큘럼 비율을 높이세요.",
    "대도깨비 왕은 RL 플레이어 상대로는 강하지만 근접 맞딜형 휴리스틱 상대로는 승률이 낮습니다. 휴리스틱 상대 비중을 높이거나 근접 강타(`MeleeSlam`)·돌진(`ChargeDash`) 적중 보상을 강화하면 균형 잡힌 보스 AI가 됩니다."
  ],
  "cpp_parity": [
    {
      "model_file": "data/rl_models/boss_dokkaebi_king.json",
      "model_id": "dokkaebi_king_ingame_fun_ppo",
      "arena": "boss",
      "obs_dim": 24,
      "action_dim": 8,
      "training_episodes": 504,
      "elo_rating": 1544,
      "samples_tested": 32,
      "max_abs_logit_diff": 4e-07,
      "mean_abs_logit_diff": 0.0,
      "greedy_argmax_match_pct": 100.0,
      "cpp_mask_violations": 0,
      "ipc_avg_ms": 0.349,
      "status": "PASS"
    },
    {
      "model_file": "data/rl_models/mirror_policy.json",
      "model_id": "mirror_self_champion_ppo",
      "arena": "mindscape",
      "obs_dim": 30,
      "action_dim": 8,
      "training_episodes": 788,
      "elo_rating": 1908,
      "samples_tested": 32,
      "max_abs_logit_diff": 1e-06,
      "mean_abs_logit_diff": 1e-07,
      "greedy_argmax_match_pct": 100.0,
      "cpp_mask_violations": 0,
      "ipc_avg_ms": 0.335,
      "status": "PASS"
    },
    {
      "model_file": "data/rl_models/mirror_stage1.json",
      "model_id": "mirror_self_stage1_ppo",
      "arena": "mindscape",
      "obs_dim": 30,
      "action_dim": 8,
      "training_episodes": 146,
      "elo_rating": 1277,
      "samples_tested": 32,
      "max_abs_logit_diff": 5e-07,
      "mean_abs_logit_diff": 1e-07,
      "greedy_argmax_match_pct": 100.0,
      "cpp_mask_violations": 0,
      "ipc_avg_ms": 0.348,
      "status": "PASS"
    },
    {
      "model_file": "data/rl_models/mirror_stage2.json",
      "model_id": "mirror_self_stage2_ppo",
      "arena": "mindscape",
      "obs_dim": 30,
      "action_dim": 8,
      "training_episodes": 316,
      "elo_rating": 1561,
      "samples_tested": 32,
      "max_abs_logit_diff": 6e-07,
      "mean_abs_logit_diff": 1e-07,
      "greedy_argmax_match_pct": 100.0,
      "cpp_mask_violations": 0,
      "ipc_avg_ms": 0.374,
      "status": "PASS"
    },
    {
      "model_file": "data/rl_models/mirror_stage3.json",
      "model_id": "mirror_self_stage3_ppo",
      "arena": "mindscape",
      "obs_dim": 30,
      "action_dim": 8,
      "training_episodes": 492,
      "elo_rating": 1621,
      "samples_tested": 32,
      "max_abs_logit_diff": 3e-07,
      "mean_abs_logit_diff": 0.0,
      "greedy_argmax_match_pct": 100.0,
      "cpp_mask_violations": 0,
      "ipc_avg_ms": 0.338,
      "status": "PASS"
    },
    {
      "model_file": "data/rl_models/mirror_stage4.json",
      "model_id": "mirror_self_stage4_ppo",
      "arena": "mindscape",
      "obs_dim": 30,
      "action_dim": 8,
      "training_episodes": 635,
      "elo_rating": 1761,
      "samples_tested": 32,
      "max_abs_logit_diff": 6e-07,
      "mean_abs_logit_diff": 1e-07,
      "greedy_argmax_match_pct": 100.0,
      "cpp_mask_violations": 0,
      "ipc_avg_ms": 0.354,
      "status": "PASS"
    },
    {
      "model_file": "data/rl_models/mirror_stage5.json",
      "model_id": "mirror_self_stage5_ppo",
      "arena": "mindscape",
      "obs_dim": 30,
      "action_dim": 8,
      "training_episodes": 788,
      "elo_rating": 1908,
      "samples_tested": 32,
      "max_abs_logit_diff": 7e-07,
      "mean_abs_logit_diff": 1e-07,
      "greedy_argmax_match_pct": 100.0,
      "cpp_mask_violations": 0,
      "ipc_avg_ms": 0.352,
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
        "mean_return": -12.494,
        "std_return": 0.869,
        "mean_steps": 60.1,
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
          "total_actions": 961,
          "entropy": 1.8241,
          "max_entropy": 2.0794,
          "normalized_entropy": 0.8772,
          "dominant_action": "RetreatKite",
          "dominant_pct": 23.3,
          "mode_collapse": false,
          "distribution": {
            "IdleStrafe": {
              "count": 191,
              "pct": 19.9
            },
            "ChaseMelee": {
              "count": 214,
              "pct": 22.3
            },
            "MeleeSlash": {
              "count": 151,
              "pct": 15.7
            },
            "DashEvade": {
              "count": 98,
              "pct": 10.2
            },
            "CastSkill0": {
              "count": 30,
              "pct": 3.1
            },
            "CastSkill1": {
              "count": 31,
              "pct": 3.2
            },
            "CastSkill2": {
              "count": 22,
              "pct": 2.3
            },
            "RetreatKite": {
              "count": 224,
              "pct": 23.3
            }
          }
        },
        "name": "random_baseline",
        "elo_rating": null
      },
      {
        "episodes": 16,
        "wins": 6,
        "losses": 10,
        "draws": 0,
        "win_rate_pct": 37.5,
        "mean_return": -5.066,
        "std_return": 11.226,
        "mean_steps": 145.6,
        "mask_violations": 0,
        "loadout_win_rates": {
          "thunder_stomp+crimson_barrage+aegis_heal": 33.3,
          "tiger_claw_slash+crimson_barrage+aegis_heal": 0.0,
          "tiger_claw_slash+ember_bolt+dosa_wind_ward": 100.0,
          "whirlwind_slash+ember_bolt+aegis_heal": 33.3,
          "whirlwind_slash+sanctuary_nova+battle_rush": 0.0,
          "whirlwind_slash+thunder_stomp+dosa_wind_ward": 50.0
        },
        "action_stats": {
          "total_actions": 2330,
          "entropy": 1.6187,
          "max_entropy": 2.0794,
          "normalized_entropy": 0.7784,
          "dominant_action": "RetreatKite",
          "dominant_pct": 43.7,
          "mode_collapse": false,
          "distribution": {
            "IdleStrafe": {
              "count": 244,
              "pct": 10.5
            },
            "ChaseMelee": {
              "count": 190,
              "pct": 8.2
            },
            "MeleeSlash": {
              "count": 364,
              "pct": 15.6
            },
            "DashEvade": {
              "count": 372,
              "pct": 16.0
            },
            "CastSkill0": {
              "count": 66,
              "pct": 2.8
            },
            "CastSkill1": {
              "count": 44,
              "pct": 1.9
            },
            "CastSkill2": {
              "count": 31,
              "pct": 1.3
            },
            "RetreatKite": {
              "count": 1019,
              "pct": 43.7
            }
          }
        },
        "name": "mirror_stage1",
        "elo_rating": 1277
      },
      {
        "episodes": 16,
        "wins": 4,
        "losses": 11,
        "draws": 1,
        "win_rate_pct": 28.1,
        "mean_return": -7.796,
        "std_return": 10.478,
        "mean_steps": 181.6,
        "mask_violations": 0,
        "loadout_win_rates": {
          "thunder_stomp+crimson_barrage+aegis_heal": 16.7,
          "tiger_claw_slash+crimson_barrage+aegis_heal": 0.0,
          "tiger_claw_slash+ember_bolt+dosa_wind_ward": 33.3,
          "whirlwind_slash+ember_bolt+aegis_heal": 0.0,
          "whirlwind_slash+sanctuary_nova+battle_rush": 66.7,
          "whirlwind_slash+thunder_stomp+dosa_wind_ward": 50.0
        },
        "action_stats": {
          "total_actions": 2905,
          "entropy": 1.5962,
          "max_entropy": 2.0794,
          "normalized_entropy": 0.7676,
          "dominant_action": "RetreatKite",
          "dominant_pct": 40.0,
          "mode_collapse": false,
          "distribution": {
            "IdleStrafe": {
              "count": 161,
              "pct": 5.5
            },
            "ChaseMelee": {
              "count": 200,
              "pct": 6.9
            },
            "MeleeSlash": {
              "count": 707,
              "pct": 24.3
            },
            "DashEvade": {
              "count": 490,
              "pct": 16.9
            },
            "CastSkill0": {
              "count": 92,
              "pct": 3.2
            },
            "CastSkill1": {
              "count": 56,
              "pct": 1.9
            },
            "CastSkill2": {
              "count": 37,
              "pct": 1.3
            },
            "RetreatKite": {
              "count": 1162,
              "pct": 40.0
            }
          }
        },
        "name": "mirror_stage2",
        "elo_rating": 1561
      },
      {
        "episodes": 16,
        "wins": 9,
        "losses": 7,
        "draws": 0,
        "win_rate_pct": 56.2,
        "mean_return": -1.39,
        "std_return": 12.251,
        "mean_steps": 185.2,
        "mask_violations": 0,
        "loadout_win_rates": {
          "thunder_stomp+crimson_barrage+aegis_heal": 0.0,
          "tiger_claw_slash+crimson_barrage+aegis_heal": 50.0,
          "tiger_claw_slash+ember_bolt+dosa_wind_ward": 100.0,
          "whirlwind_slash+ember_bolt+aegis_heal": 66.7,
          "whirlwind_slash+sanctuary_nova+battle_rush": 100.0,
          "whirlwind_slash+thunder_stomp+dosa_wind_ward": 0.0
        },
        "action_stats": {
          "total_actions": 2963,
          "entropy": 1.7264,
          "max_entropy": 2.0794,
          "normalized_entropy": 0.8302,
          "dominant_action": "IdleStrafe",
          "dominant_pct": 29.8,
          "mode_collapse": false,
          "distribution": {
            "IdleStrafe": {
              "count": 883,
              "pct": 29.8
            },
            "ChaseMelee": {
              "count": 213,
              "pct": 7.2
            },
            "MeleeSlash": {
              "count": 750,
              "pct": 25.3
            },
            "DashEvade": {
              "count": 488,
              "pct": 16.5
            },
            "CastSkill0": {
              "count": 97,
              "pct": 3.3
            },
            "CastSkill1": {
              "count": 64,
              "pct": 2.2
            },
            "CastSkill2": {
              "count": 39,
              "pct": 1.3
            },
            "RetreatKite": {
              "count": 429,
              "pct": 14.5
            }
          }
        },
        "name": "mirror_stage3",
        "elo_rating": 1621
      },
      {
        "episodes": 16,
        "wins": 9,
        "losses": 7,
        "draws": 0,
        "win_rate_pct": 56.2,
        "mean_return": -1.066,
        "std_return": 10.556,
        "mean_steps": 174.4,
        "mask_violations": 0,
        "loadout_win_rates": {
          "thunder_stomp+crimson_barrage+aegis_heal": 100.0,
          "tiger_claw_slash+crimson_barrage+aegis_heal": 0.0,
          "tiger_claw_slash+ember_bolt+dosa_wind_ward": 33.3,
          "whirlwind_slash+ember_bolt+aegis_heal": 66.7,
          "whirlwind_slash+sanctuary_nova+battle_rush": 66.7,
          "whirlwind_slash+thunder_stomp+dosa_wind_ward": 50.0
        },
        "action_stats": {
          "total_actions": 2790,
          "entropy": 1.635,
          "max_entropy": 2.0794,
          "normalized_entropy": 0.7862,
          "dominant_action": "RetreatKite",
          "dominant_pct": 37.1,
          "mode_collapse": false,
          "distribution": {
            "IdleStrafe": {
              "count": 138,
              "pct": 4.9
            },
            "ChaseMelee": {
              "count": 237,
              "pct": 8.5
            },
            "MeleeSlash": {
              "count": 708,
              "pct": 25.4
            },
            "DashEvade": {
              "count": 478,
              "pct": 17.1
            },
            "CastSkill0": {
              "count": 94,
              "pct": 3.4
            },
            "CastSkill1": {
              "count": 61,
              "pct": 2.2
            },
            "CastSkill2": {
              "count": 40,
              "pct": 1.4
            },
            "RetreatKite": {
              "count": 1034,
              "pct": 37.1
            }
          }
        },
        "name": "mirror_stage4",
        "elo_rating": 1761
      },
      {
        "episodes": 16,
        "wins": 8,
        "losses": 8,
        "draws": 0,
        "win_rate_pct": 50.0,
        "mean_return": -3.011,
        "std_return": 10.991,
        "mean_steps": 171.2,
        "mask_violations": 0,
        "loadout_win_rates": {
          "thunder_stomp+crimson_barrage+aegis_heal": 33.3,
          "tiger_claw_slash+crimson_barrage+aegis_heal": 100.0,
          "tiger_claw_slash+ember_bolt+dosa_wind_ward": 66.7,
          "whirlwind_slash+ember_bolt+aegis_heal": 33.3,
          "whirlwind_slash+sanctuary_nova+battle_rush": 33.3,
          "whirlwind_slash+thunder_stomp+dosa_wind_ward": 50.0
        },
        "action_stats": {
          "total_actions": 2739,
          "entropy": 1.6789,
          "max_entropy": 2.0794,
          "normalized_entropy": 0.8074,
          "dominant_action": "RetreatKite",
          "dominant_pct": 35.7,
          "mode_collapse": false,
          "distribution": {
            "IdleStrafe": {
              "count": 158,
              "pct": 5.8
            },
            "ChaseMelee": {
              "count": 332,
              "pct": 12.1
            },
            "MeleeSlash": {
              "count": 609,
              "pct": 22.2
            },
            "DashEvade": {
              "count": 477,
              "pct": 17.4
            },
            "CastSkill0": {
              "count": 90,
              "pct": 3.3
            },
            "CastSkill1": {
              "count": 57,
              "pct": 2.1
            },
            "CastSkill2": {
              "count": 38,
              "pct": 1.4
            },
            "RetreatKite": {
              "count": 978,
              "pct": 35.7
            }
          }
        },
        "name": "mirror_stage5",
        "elo_rating": 1908
      },
      {
        "episodes": 16,
        "wins": 8,
        "losses": 8,
        "draws": 0,
        "win_rate_pct": 50.0,
        "mean_return": -3.011,
        "std_return": 10.991,
        "mean_steps": 171.2,
        "mask_violations": 0,
        "loadout_win_rates": {
          "thunder_stomp+crimson_barrage+aegis_heal": 33.3,
          "tiger_claw_slash+crimson_barrage+aegis_heal": 100.0,
          "tiger_claw_slash+ember_bolt+dosa_wind_ward": 66.7,
          "whirlwind_slash+ember_bolt+aegis_heal": 33.3,
          "whirlwind_slash+sanctuary_nova+battle_rush": 33.3,
          "whirlwind_slash+thunder_stomp+dosa_wind_ward": 50.0
        },
        "action_stats": {
          "total_actions": 2739,
          "entropy": 1.6789,
          "max_entropy": 2.0794,
          "normalized_entropy": 0.8074,
          "dominant_action": "RetreatKite",
          "dominant_pct": 35.7,
          "mode_collapse": false,
          "distribution": {
            "IdleStrafe": {
              "count": 158,
              "pct": 5.8
            },
            "ChaseMelee": {
              "count": 332,
              "pct": 12.1
            },
            "MeleeSlash": {
              "count": 609,
              "pct": 22.2
            },
            "DashEvade": {
              "count": 477,
              "pct": 17.4
            },
            "CastSkill0": {
              "count": 90,
              "pct": 3.3
            },
            "CastSkill1": {
              "count": 57,
              "pct": 2.1
            },
            "CastSkill2": {
              "count": 38,
              "pct": 1.4
            },
            "RetreatKite": {
              "count": 978,
              "pct": 35.7
            }
          }
        },
        "name": "mirror_policy",
        "elo_rating": 1908
      },
      {
        "episodes": 16,
        "wins": 8,
        "losses": 6,
        "draws": 2,
        "win_rate_pct": 56.2,
        "mean_return": -5.217,
        "std_return": 4.557,
        "mean_steps": 322.2,
        "mask_violations": 0,
        "loadout_win_rates": {
          "thunder_stomp+crimson_barrage+aegis_heal": 100.0,
          "tiger_claw_slash+crimson_barrage+aegis_heal": 50.0,
          "tiger_claw_slash+ember_bolt+dosa_wind_ward": 100.0,
          "whirlwind_slash+ember_bolt+aegis_heal": 33.3,
          "whirlwind_slash+sanctuary_nova+battle_rush": 0.0,
          "whirlwind_slash+thunder_stomp+dosa_wind_ward": 50.0
        },
        "action_stats": {
          "total_actions": 5156,
          "entropy": 1.3461,
          "max_entropy": 2.0794,
          "normalized_entropy": 0.6473,
          "dominant_action": "ChaseMelee",
          "dominant_pct": 55.0,
          "mode_collapse": false,
          "distribution": {
            "IdleStrafe": {
              "count": 102,
              "pct": 2.0
            },
            "ChaseMelee": {
              "count": 2836,
              "pct": 55.0
            },
            "MeleeSlash": {
              "count": 245,
              "pct": 4.8
            },
            "DashEvade": {
              "count": 970,
              "pct": 18.8
            },
            "CastSkill0": {
              "count": 125,
              "pct": 2.4
            },
            "CastSkill1": {
              "count": 83,
              "pct": 1.6
            },
            "CastSkill2": {
              "count": 49,
              "pct": 1.0
            },
            "RetreatKite": {
              "count": 746,
              "pct": 14.5
            }
          }
        },
        "name": "mirror_policy_vs_kite",
        "elo_rating": 1908
      }
    ],
    "head_to_head": [
      {
        "episodes": 16,
        "wins": 7,
        "losses": 2,
        "draws": 7,
        "win_rate_pct": 65.6,
        "mean_return": -4.905,
        "std_return": 4.743,
        "mean_steps": 332.8,
        "mask_violations": 0,
        "loadout_win_rates": {
          "thunder_stomp+crimson_barrage+aegis_heal": 50.0,
          "tiger_claw_slash+crimson_barrage+aegis_heal": 50.0,
          "tiger_claw_slash+ember_bolt+dosa_wind_ward": 100.0,
          "whirlwind_slash+ember_bolt+aegis_heal": 50.0,
          "whirlwind_slash+sanctuary_nova+battle_rush": 50.0,
          "whirlwind_slash+thunder_stomp+dosa_wind_ward": 100.0
        },
        "action_stats": {
          "total_actions": 5325,
          "entropy": 1.3406,
          "max_entropy": 2.0794,
          "normalized_entropy": 0.6447,
          "dominant_action": "ChaseMelee",
          "dominant_pct": 56.5,
          "mode_collapse": false,
          "distribution": {
            "IdleStrafe": {
              "count": 99,
              "pct": 1.9
            },
            "ChaseMelee": {
              "count": 3010,
              "pct": 56.5
            },
            "MeleeSlash": {
              "count": 440,
              "pct": 8.3
            },
            "DashEvade": {
              "count": 974,
              "pct": 18.3
            },
            "CastSkill0": {
              "count": 127,
              "pct": 2.4
            },
            "CastSkill1": {
              "count": 77,
              "pct": 1.4
            },
            "CastSkill2": {
              "count": 48,
              "pct": 0.9
            },
            "RetreatKite": {
              "count": 550,
              "pct": 10.3
            }
          }
        },
        "matchup": "mirror_policy vs mirror_stage1"
      },
      {
        "episodes": 16,
        "wins": 5,
        "losses": 2,
        "draws": 9,
        "win_rate_pct": 59.4,
        "mean_return": -6.726,
        "std_return": 2.978,
        "mean_steps": 340.0,
        "mask_violations": 0,
        "loadout_win_rates": {
          "thunder_stomp+crimson_barrage+aegis_heal": 50.0,
          "tiger_claw_slash+crimson_barrage+aegis_heal": 50.0,
          "tiger_claw_slash+ember_bolt+dosa_wind_ward": 100.0,
          "whirlwind_slash+ember_bolt+aegis_heal": 66.7,
          "whirlwind_slash+sanctuary_nova+battle_rush": 33.3,
          "whirlwind_slash+thunder_stomp+dosa_wind_ward": 50.0
        },
        "action_stats": {
          "total_actions": 5440,
          "entropy": 1.3863,
          "max_entropy": 2.0794,
          "normalized_entropy": 0.6667,
          "dominant_action": "ChaseMelee",
          "dominant_pct": 54.7,
          "mode_collapse": false,
          "distribution": {
            "IdleStrafe": {
              "count": 137,
              "pct": 2.5
            },
            "ChaseMelee": {
              "count": 2978,
              "pct": 54.7
            },
            "MeleeSlash": {
              "count": 498,
              "pct": 9.2
            },
            "DashEvade": {
              "count": 958,
              "pct": 17.6
            },
            "CastSkill0": {
              "count": 133,
              "pct": 2.4
            },
            "CastSkill1": {
              "count": 73,
              "pct": 1.3
            },
            "CastSkill2": {
              "count": 53,
              "pct": 1.0
            },
            "RetreatKite": {
              "count": 610,
              "pct": 11.2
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
        "mean_return": -6.316,
        "std_return": 1.718,
        "mean_steps": 101.6,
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
          "total_actions": 1625,
          "entropy": 1.4354,
          "max_entropy": 2.0794,
          "normalized_entropy": 0.6903,
          "dominant_action": "IdleReposition",
          "dominant_pct": 39.6,
          "mode_collapse": false,
          "distribution": {
            "IdleReposition": {
              "count": 644,
              "pct": 39.6
            },
            "ChaseAStar": {
              "count": 529,
              "pct": 32.6
            },
            "MeleeSlam": {
              "count": 270,
              "pct": 16.6
            },
            "FireballRing": {
              "count": 70,
              "pct": 4.3
            },
            "AoeTelegraph": {
              "count": 54,
              "pct": 3.3
            },
            "ChargeDash": {
              "count": 15,
              "pct": 0.9
            },
            "SummonMinions": {
              "count": 28,
              "pct": 1.7
            },
            "EnrageRoar": {
              "count": 15,
              "pct": 0.9
            }
          }
        },
        "opponent": "heuristic_rush"
      },
      {
        "episodes": 16,
        "wins": 9,
        "losses": 6,
        "draws": 1,
        "win_rate_pct": 59.4,
        "mean_return": 8.994,
        "std_return": 8.345,
        "mean_steps": 259.6,
        "mask_violations": 0,
        "loadout_win_rates": {
          "thunder_stomp+crimson_barrage+aegis_heal": 16.7,
          "tiger_claw_slash+crimson_barrage+aegis_heal": 50.0,
          "tiger_claw_slash+ember_bolt+dosa_wind_ward": 100.0,
          "whirlwind_slash+ember_bolt+aegis_heal": 33.3,
          "whirlwind_slash+sanctuary_nova+battle_rush": 66.7,
          "whirlwind_slash+thunder_stomp+dosa_wind_ward": 100.0
        },
        "action_stats": {
          "total_actions": 4154,
          "entropy": 1.0092,
          "max_entropy": 2.0794,
          "normalized_entropy": 0.4853,
          "dominant_action": "ChaseAStar",
          "dominant_pct": 72.8,
          "mode_collapse": false,
          "distribution": {
            "IdleReposition": {
              "count": 418,
              "pct": 10.1
            },
            "ChaseAStar": {
              "count": 3024,
              "pct": 72.8
            },
            "MeleeSlam": {
              "count": 303,
              "pct": 7.3
            },
            "FireballRing": {
              "count": 174,
              "pct": 4.2
            },
            "AoeTelegraph": {
              "count": 139,
              "pct": 3.3
            },
            "ChargeDash": {
              "count": 31,
              "pct": 0.7
            },
            "SummonMinions": {
              "count": 52,
              "pct": 1.3
            },
            "EnrageRoar": {
              "count": 13,
              "pct": 0.3
            }
          }
        },
        "opponent": "heuristic_kite"
      },
      {
        "episodes": 16,
        "wins": 4,
        "losses": 12,
        "draws": 0,
        "win_rate_pct": 25.0,
        "mean_return": -1.634,
        "std_return": 2.504,
        "mean_steps": 326.1,
        "mask_violations": 0,
        "loadout_win_rates": {
          "thunder_stomp+crimson_barrage+aegis_heal": 0.0,
          "tiger_claw_slash+crimson_barrage+aegis_heal": 50.0,
          "tiger_claw_slash+ember_bolt+dosa_wind_ward": 0.0,
          "whirlwind_slash+ember_bolt+aegis_heal": 0.0,
          "whirlwind_slash+sanctuary_nova+battle_rush": 66.7,
          "whirlwind_slash+thunder_stomp+dosa_wind_ward": 50.0
        },
        "action_stats": {
          "total_actions": 5218,
          "entropy": 0.7575,
          "max_entropy": 2.0794,
          "normalized_entropy": 0.3643,
          "dominant_action": "ChaseAStar",
          "dominant_pct": 82.0,
          "mode_collapse": false,
          "distribution": {
            "IdleReposition": {
              "count": 350,
              "pct": 6.7
            },
            "ChaseAStar": {
              "count": 4281,
              "pct": 82.0
            },
            "MeleeSlam": {
              "count": 180,
              "pct": 3.4
            },
            "FireballRing": {
              "count": 168,
              "pct": 3.2
            },
            "AoeTelegraph": {
              "count": 145,
              "pct": 2.8
            },
            "ChargeDash": {
              "count": 23,
              "pct": 0.4
            },
            "SummonMinions": {
              "count": 62,
              "pct": 1.2
            },
            "EnrageRoar": {
              "count": 9,
              "pct": 0.2
            }
          }
        },
        "opponent": "trained_rl_player"
      }
    ]
  },
  "behavioral_probes": [
    {
      "id": "mirror_projectile_threat",
      "arena": "mindscape",
      "title": "투사체 정면 접근 반응 (proj_prox 0→0.95)",
      "before_top_action": "DashEvade",
      "before_top_pct": 26.5,
      "after_top_action": "DashEvade",
      "after_top_pct": 41.0,
      "l1_policy_shift": 0.1625,
      "responsive": true,
      "watch_actions": {
        "DashEvade": {
          "before_pct": 26.5,
          "after_pct": 41.0,
          "delta_pct": 14.5
        },
        "RetreatKite": {
          "before_pct": 5.9,
          "after_pct": 4.0,
          "delta_pct": -1.8
        },
        "IdleStrafe": {
          "before_pct": 5.0,
          "after_pct": 3.6,
          "delta_pct": -1.4
        }
      }
    },
    {
      "id": "mirror_telegraph_danger",
      "arena": "mindscape",
      "title": "예고 장판 위험 구역 반응 (zone_in_danger 0→1)",
      "before_top_action": "DashEvade",
      "before_top_pct": 26.5,
      "after_top_action": "DashEvade",
      "after_top_pct": 35.2,
      "l1_policy_shift": 0.1537,
      "responsive": true,
      "watch_actions": {
        "DashEvade": {
          "before_pct": 26.5,
          "after_pct": 35.2,
          "delta_pct": 8.7
        },
        "RetreatKite": {
          "before_pct": 5.9,
          "after_pct": 4.0,
          "delta_pct": -1.9
        },
        "ChaseMelee": {
          "before_pct": 5.4,
          "after_pct": 0.8,
          "delta_pct": -4.5
        }
      }
    },
    {
      "id": "mirror_low_hp_recovery",
      "arena": "mindscape",
      "title": "저체력 회복/방어 반응 (self_hp 80%→18%)",
      "before_top_action": "DashEvade",
      "before_top_pct": 26.5,
      "after_top_action": "DashEvade",
      "after_top_pct": 29.7,
      "l1_policy_shift": 0.1026,
      "responsive": true,
      "watch_actions": {
        "CastSkill2": {
          "before_pct": 12.4,
          "after_pct": 15.0,
          "delta_pct": 2.7
        },
        "DashEvade": {
          "before_pct": 26.5,
          "after_pct": 29.7,
          "delta_pct": 3.2
        },
        "RetreatKite": {
          "before_pct": 5.9,
          "after_pct": 4.4,
          "delta_pct": -1.4
        }
      }
    },
    {
      "id": "mirror_range_adaptation",
      "arena": "mindscape",
      "title": "교전 거리 적응 (원거리 294px → 근접 35px)",
      "before_top_action": "ChaseMelee",
      "before_top_pct": 61.5,
      "after_top_action": "DashEvade",
      "after_top_pct": 37.2,
      "l1_policy_shift": 0.6953,
      "responsive": true,
      "watch_actions": {
        "MeleeSlash": {
          "before_pct": 1.4,
          "after_pct": 8.0,
          "delta_pct": 6.6
        },
        "CastSkill0": {
          "before_pct": 6.7,
          "after_pct": 21.7,
          "delta_pct": 15.0
        },
        "ChaseMelee": {
          "before_pct": 61.5,
          "after_pct": 1.2,
          "delta_pct": -60.3
        }
      }
    },
    {
      "id": "mirror_wall_awareness",
      "arena": "mindscape",
      "title": "벽/구석 인지 반응 (wall_N/S/W 1.0→0.05)",
      "before_top_action": "DashEvade",
      "before_top_pct": 26.5,
      "after_top_action": "DashEvade",
      "after_top_pct": 28.8,
      "l1_policy_shift": 0.1121,
      "responsive": true,
      "watch_actions": {
        "ChaseMelee": {
          "before_pct": 5.4,
          "after_pct": 9.0,
          "delta_pct": 3.6
        },
        "DashEvade": {
          "before_pct": 26.5,
          "after_pct": 28.8,
          "delta_pct": 2.2
        },
        "RetreatKite": {
          "before_pct": 5.9,
          "after_pct": 11.0,
          "delta_pct": 5.1
        }
      }
    },
    {
      "id": "boss_range_adaptation",
      "arena": "boss",
      "title": "보스 거리 적응 (원거리 234px → 근접 50px)",
      "before_top_action": "SummonMinions",
      "before_top_pct": 21.2,
      "after_top_action": "MeleeSlam",
      "after_top_pct": 24.9,
      "l1_policy_shift": 0.1004,
      "responsive": true,
      "watch_actions": {
        "MeleeSlam": {
          "before_pct": 16.1,
          "after_pct": 24.9,
          "delta_pct": 8.8
        },
        "FireballRing": {
          "before_pct": 12.1,
          "after_pct": 10.4,
          "delta_pct": -1.7
        },
        "ChargeDash": {
          "before_pct": 14.5,
          "after_pct": 12.7,
          "delta_pct": -1.7
        }
      }
    },
    {
      "id": "boss_enrage_readiness",
      "arena": "boss",
      "title": "보스 저체력 광폭화 인지 (hp 85%→42%, can_enrage=1)",
      "before_top_action": "SummonMinions",
      "before_top_pct": 22.5,
      "after_top_action": "EnrageRoar",
      "after_top_pct": 19.2,
      "l1_policy_shift": 0.159,
      "responsive": true,
      "watch_actions": {
        "EnrageRoar": {
          "before_pct": 11.1,
          "after_pct": 19.2,
          "delta_pct": 8.1
        },
        "AoeTelegraph": {
          "before_pct": 14.4,
          "after_pct": 11.5,
          "delta_pct": -3.0
        },
        "FireballRing": {
          "before_pct": 12.9,
          "after_pct": 14.2,
          "delta_pct": 1.3
        }
      }
    }
  ]
}
```
<!-- RL_EVAL_REPORT_JSON_END -->

</details>
