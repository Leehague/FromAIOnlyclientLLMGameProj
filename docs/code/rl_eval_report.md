# 장백비록 RL 정책 종합 평가 & C++ 추론 정합성 리포트

> **종합 판정**: **❌ FAIL** | **생성 시각**: `2026-12-06 18:44:02` | **Git HEAD**: `33205b0` | **관측 규격**: `Mindscape 30d→8a`, `Boss 24d→8a`

이 문서는 **사람과 LLM이 동일한 단일 파일로 평가 결과를 즉시 파악**할 수 있도록 설계되었습니다. 상단은 시각화 표·ASCII 분포·진단 요약을 제공하며, 하단 `<details>` 블록에 LLM/CI용 정규 JSON 스냅샷(`jangbaek_rl_eval_v1`)을 포함합니다.

## 1. 종합 검증 체크리스트 및 진단 권고

| 상태 | 항목 | 측정 결과 | 통과 기준 |
| :---: | :--- | :--- | :--- |
| ✅ PASS | Python(PyTorch) ↔ C++ RLPolicyModel 수치·마스킹 일치성 | `max_diff=7.00e-07, mask_violations=0 (7 models)` | max_diff < 1e-4, argmax 100%, violations == 0 |
| ⚠️ WARN | 심상 거울 자아 챔피언 승률 (vs C++ 전술 휴리스틱) | `Champion 55.0% vs Random 5.0% (Δ+50.0%p, ret=+1.57)` | Champion >= 60% and lift >= +35%p over Random |
| ✅ PASS | 심상 거울 자아 액션 다양성 (Mode Collapse 방지) | `norm_entropy=0.62, top=RetreatKite (46.0%)` | dominant < 90% and norm_entropy >= 0.35 |
| ✅ PASS | 심상 Self-Play 세대 진화 (Champion vs Stage 1) | `Champion win%=55.0% (W:4 L:2 D:14)` | Champion vs Stage 1 >= 55% |
| ✅ PASS | 대도깨비 왕 쇠뿔 전투 수행력 (boss_dokkaebi_king) | `vs_Heuristic(Lv4)=0.0%, vs_RL_Player(Lv4)=52.5%` | 최소 1개 기준선 이상 승률 >= 45% |
| ❌ FAIL | 확장 관측 특징(투사체·장판·체력·거리·벽) 반응성 프로브 | `0/7 프로브에서 유의미한 정책 변화 (L1 >= 0.03)` | >= 5/7 프로브 반응 |

### 핵심 해석 및 다음 조치 권고
- 심상 거울 자아의 대 휴리스틱 승률이 목표치(60%) 미만입니다. `--mirror-steps`를 늘리거나 1단계 커리큘럼 비율을 높이세요.
- 대도깨비 왕은 RL 플레이어 상대로는 강하지만 근접 맞딜형 휴리스틱 상대로는 승률이 낮습니다. 휴리스틱 상대 비중을 높이거나 근접 강타(`MeleeSlam`)·돌진(`ChargeDash`) 적중 보상을 강화하면 균형 잡힌 보스 AI가 됩니다.
- 반응도가 낮은 프로브(mirror_projectile_threat, mirror_telegraph_danger, mirror_low_hp_recovery, mirror_range_adaptation, mirror_wall_awareness, boss_range_adaptation, boss_enrage_readiness)의 상황이 학습 중 충분히 자주 발생하도록 에피소드 다양화 또는 보상 가중치 보강을 검토하세요.

## 2. [3단계] Python(PyTorch) ↔ 실제 C++ `RLPolicyModel` 추론 정합성

`JangbaekRPG.exe --rl-env`의 `infer` IPC 명령으로 실제 컴파일된 C++ MLP 추론기와 PyTorch 출력 로짓·마스킹 Argmax를 직접 대조한 결과입니다.

| 모델 파일 | 아레나 | 차원 | 검증 샘플 | 최대 로짓 오차 | Argmax 일치율 | 마스킹 위반 | 판정 |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: | :---: |
| `data/rl_models/boss_dokkaebi_king.json` | `boss` | `24d→8a` | 48 | `4.00e-07` | `100.0%` | `0` | ✅ PASS |
| `data/rl_models/mirror_policy.json` | `mindscape` | `30d→8a` | 48 | `7.00e-07` | `100.0%` | `0` | ✅ PASS |
| `data/rl_models/mirror_stage1.json` | `mindscape` | `30d→8a` | 48 | `5.00e-07` | `100.0%` | `0` | ✅ PASS |
| `data/rl_models/mirror_stage2.json` | `mindscape` | `30d→8a` | 48 | `5.00e-07` | `100.0%` | `0` | ✅ PASS |
| `data/rl_models/mirror_stage3.json` | `mindscape` | `30d→8a` | 48 | `7.00e-07` | `100.0%` | `0` | ✅ PASS |
| `data/rl_models/mirror_stage4.json` | `mindscape` | `30d→8a` | 48 | `7.00e-07` | `100.0%` | `0` | ✅ PASS |
| `data/rl_models/mirror_stage5.json` | `mindscape` | `30d→8a` | 48 | `7.00e-07` | `100.0%` | `0` | ✅ PASS |

## 3. [2단계] 심상 거울 자아 (`mindscape`) 성능 및 행동 분포

### 3.1 단계별 성장 곡선 (vs C++ 전술 휴리스틱)

| 정책 | Elo (메타) | 승/패/무 | 승률 | 평균 리턴 | 평균 스텝 | 정규화 엔트로피 | 최다 액션 |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: | :--- |
| `random_baseline` | - | `1/19/0` | **5.0%** | `-9.55` | `74.1` | `0.87` | `RetreatKite` (23.1%) |
| `mirror_stage1` | 1342 | `9/11/0` | **45.0%** | `+0.04` | `141.2` | `0.63` | `IdleStrafe` (45.2%) |
| `mirror_stage2` | 1442 | `11/9/0` | **55.0%** | `+2.78` | `155.0` | `0.62` | `IdleStrafe` (46.0%) |
| `mirror_stage3` | 1542 | `6/14/0` | **30.0%** | `-3.16` | `123.5` | `0.63` | `IdleStrafe` (45.0%) |
| `mirror_stage4` | 1680 | `7/13/0` | **35.0%** | `-2.94` | `142.2` | `0.62` | `RetreatKite` (45.7%) |
| `mirror_stage5` | 2057 | `11/9/0` | **55.0%** | `+1.57` | `172.3` | `0.62` | `RetreatKite` (46.0%) |
| `mirror_policy` | 2057 | `11/9/0` | **55.0%** | `+1.57` | `172.3` | `0.62` | `RetreatKite` (46.0%) |

### 3.2 Self-Play 세대 간 대결 (Champion vs 초기 세대)

| 매치업 | 승/패/무 | Champion 승률 | 평균 리턴 | 평균 스텝 |
| :--- | :---: | :---: | :---: | :---: |
| `mirror_policy vs mirror_stage1` | `4/2/14` | **55.0%** | `-7.37` | `360.0` |
| `mirror_policy vs mirror_stage3` | `2/4/14` | **45.0%** | `-8.27` | `349.2` |

### 3.3 심상 챔피언 (`mirror_policy.json`) 8종 액션 분포

```text
  IdleStrafe    | ---------------- |   0.0% (0)
  ChaseMelee    | ---------------- |   0.0% (0)
  MeleeSlash    | #####----------- |  29.3% (1009)
  DashEvade     | ###------------- |  17.7% (611)
  CastSkill0    | #--------------- |   3.4% (117)
  CastSkill1    | ---------------- |   2.1% (73)
  CastSkill2    | ---------------- |   1.5% (51)
  RetreatKite   | #######--------- |  46.0% (1586)
```

## 4. [2단계] 대도깨비 왕 쇠뿔 (`boss_dokkaebi_king.json`) 평가

| 상대 플레이어 | 승/패/무 | 보스 승률 | 평균 리턴 | 평균 스텝 | 정규화 엔트로피 | 최다 액션 |
| :--- | :---: | :---: | :---: | :---: | :---: | :--- |
| `heuristic_lv4` | `0/20/0` | **0.0%** | `-12.88` | `68.6` | `0.08` | `IdleReposition` (96.9%) |
| `trained_rl_player_lv4` | `6/5/9` | **52.5%** | `-13.11` | `360.0` | `0.09` | `IdleReposition` (96.5%) |

### 4.1 보스 8종 액션 분포 (`trained_rl_player_lv4` 대전 기준)

```text
  IdleReposition  | ###############- |  96.5% (6945)
  ChaseAStar      | ---------------- |   0.0% (0)
  MeleeSlam       | ---------------- |   0.0% (0)
  FireballRing    | ---------------- |   1.3% (91)
  AoeTelegraph    | ---------------- |   1.2% (84)
  ChargeDash      | ---------------- |   0.0% (0)
  SummonMinions   | ---------------- |   1.1% (80)
  EnrageRoar      | ---------------- |   0.0% (0)
```

## 5. [2단계] 상황별 반응성 프로브 (Counterfactual Probes)

동일한 기준 상태에서 **특정 관측 특징(투사체·장판·체력·거리·벽)만 변화**시켰을 때 정책 확률 분포가 얼마나 민감하게 반응하는지 검증합니다.

| 아레나 | 시나리오 | 변화 전 최우선 액션 | 변화 후 최우선 액션 | L1 정책 변화량 | 주요 액션 확률 변화 |
| :---: | :--- | :--- | :--- | :---: | :--- |
| `mindscape` | 투사체 정면 접근 반응 (proj_prox 0→0.95) | `CastSkill0` (33.2%) | `CastSkill0` (33.2%) | ⚠️ `0.001` | `DashEvade` 23.2%→23.1% (-0.1%p), `RetreatKite` 1.5%→1.5% (+0.0%p), `IdleStrafe` 0.9%→1.0% (+0.0%p) |
| `mindscape` | 예고 장판 위험 구역 반응 (zone_in_danger 0→1) | `CastSkill0` (33.2%) | `CastSkill0` (33.4%) | ⚠️ `0.003` | `DashEvade` 23.2%→23.3% (+0.1%p), `RetreatKite` 1.5%→1.4% (-0.0%p), `ChaseMelee` 0.4%→0.4% (-0.0%p) |
| `mindscape` | 저체력 회복/방어 반응 (self_hp 80%→18%) | `CastSkill0` (33.2%) | `CastSkill0` (33.4%) | ⚠️ `0.003` | `CastSkill2` 5.6%→5.6% (-0.0%p), `DashEvade` 23.2%→23.3% (+0.1%p), `RetreatKite` 1.5%→1.4% (-0.0%p) |
| `mindscape` | 교전 거리 적응 (원거리 294px → 근접 35px) | `CastSkill0` (32.8%) | `CastSkill0` (33.3%) | ⚠️ `0.007` | `MeleeSlash` 3.1%→3.0% (-0.1%p), `CastSkill0` 32.8%→33.3% (+0.6%p), `ChaseMelee` 0.4%→0.4% (-0.1%p) |
| `mindscape` | 벽/구석 인지 반응 (wall_N/S/W 1.0→0.05) | `CastSkill0` (33.2%) | `CastSkill0` (32.2%) | ⚠️ `0.017` | `ChaseMelee` 0.4%→0.5% (+0.1%p), `DashEvade` 23.2%→22.9% (-0.3%p), `RetreatKite` 1.5%→1.8% (+0.3%p) |
| `boss` | 보스 거리 적응 (원거리 234px → 근접 50px) | `SummonMinions` (24.2%) | `SummonMinions` (24.0%) | ⚠️ `0.007` | `MeleeSlam` 8.7%→8.6% (-0.1%p), `FireballRing` 14.7%→14.8% (+0.1%p), `ChargeDash` 8.1%→8.0% (-0.1%p) |
| `boss` | 보스 저체력 광폭화 인지 (hp 85%→42%, can_enrage=1) | `SummonMinions` (21.3%) | `EnrageRoar` (21.3%) | ⚠️ `0.015` | `EnrageRoar` 19.8%→21.3% (+1.5%p), `AoeTelegraph` 15.7%→15.4% (-0.3%p), `FireballRing` 12.9%→12.8% (-0.1%p) |

---

<details>
<summary>🤖 LLM / 자동화 파이프라인용 정규 JSON 데이터 (jangbaek_rl_eval_v1)</summary>

<!-- RL_EVAL_REPORT_JSON_BEGIN -->
```json
{
  "schema_version": "jangbaek_rl_eval_v1",
  "meta": {
    "generated_at": "2026-12-06 18:44:02",
    "git_commit": "33205b0",
    "protocol": "jangbaek_rl_v1",
    "mirror_obs_dim": 30,
    "mirror_action_dim": 8,
    "boss_obs_dim": 24,
    "boss_action_dim": 8,
    "episodes_per_benchmark": 20,
    "parity_samples_per_model": 48,
    "elapsed_sec": 26.58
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
      "metric": "Champion 55.0% vs Random 5.0% (Δ+50.0%p, ret=+1.57)",
      "threshold": "Champion >= 60% and lift >= +35%p over Random"
    },
    {
      "id": "mindscape_action_diversity",
      "title": "심상 거울 자아 액션 다양성 (Mode Collapse 방지)",
      "status": "PASS",
      "metric": "norm_entropy=0.62, top=RetreatKite (46.0%)",
      "threshold": "dominant < 90% and norm_entropy >= 0.35"
    },
    {
      "id": "mindscape_selfplay_progression",
      "title": "심상 Self-Play 세대 진화 (Champion vs Stage 1)",
      "status": "PASS",
      "metric": "Champion win%=55.0% (W:4 L:2 D:14)",
      "threshold": "Champion vs Stage 1 >= 55%"
    },
    {
      "id": "boss_combat_competence",
      "title": "대도깨비 왕 쇠뿔 전투 수행력 (boss_dokkaebi_king)",
      "status": "PASS",
      "metric": "vs_Heuristic(Lv4)=0.0%, vs_RL_Player(Lv4)=52.5%",
      "threshold": "최소 1개 기준선 이상 승률 >= 45%"
    },
    {
      "id": "counterfactual_feature_sensitivity",
      "title": "확장 관측 특징(투사체·장판·체력·거리·벽) 반응성 프로브",
      "status": "FAIL",
      "metric": "0/7 프로브에서 유의미한 정책 변화 (L1 >= 0.03)",
      "threshold": ">= 5/7 프로브 반응"
    }
  ],
  "recommendations": [
    "심상 거울 자아의 대 휴리스틱 승률이 목표치(60%) 미만입니다. `--mirror-steps`를 늘리거나 1단계 커리큘럼 비율을 높이세요.",
    "대도깨비 왕은 RL 플레이어 상대로는 강하지만 근접 맞딜형 휴리스틱 상대로는 승률이 낮습니다. 휴리스틱 상대 비중을 높이거나 근접 강타(`MeleeSlam`)·돌진(`ChargeDash`) 적중 보상을 강화하면 균형 잡힌 보스 AI가 됩니다.",
    "반응도가 낮은 프로브(mirror_projectile_threat, mirror_telegraph_danger, mirror_low_hp_recovery, mirror_range_adaptation, mirror_wall_awareness, boss_range_adaptation, boss_enrage_readiness)의 상황이 학습 중 충분히 자주 발생하도록 에피소드 다양화 또는 보상 가중치 보강을 검토하세요."
  ],
  "cpp_parity": [
    {
      "model_file": "data/rl_models/boss_dokkaebi_king.json",
      "model_id": "dokkaebi_king_ppo_v1",
      "arena": "boss",
      "obs_dim": 24,
      "action_dim": 8,
      "training_episodes": 640,
      "elo_rating": 1571,
      "samples_tested": 48,
      "max_abs_logit_diff": 4e-07,
      "mean_abs_logit_diff": 0.0,
      "greedy_argmax_match_pct": 100.0,
      "cpp_mask_violations": 0,
      "ipc_avg_ms": 0.353,
      "status": "PASS"
    },
    {
      "model_file": "data/rl_models/mirror_policy.json",
      "model_id": "mirror_self_champion_ppo",
      "arena": "mindscape",
      "obs_dim": 30,
      "action_dim": 8,
      "training_episodes": 1190,
      "elo_rating": 2057,
      "samples_tested": 48,
      "max_abs_logit_diff": 7e-07,
      "mean_abs_logit_diff": 1e-07,
      "greedy_argmax_match_pct": 100.0,
      "cpp_mask_violations": 0,
      "ipc_avg_ms": 0.339,
      "status": "PASS"
    },
    {
      "model_file": "data/rl_models/mirror_stage1.json",
      "model_id": "mirror_self_stage1_ppo",
      "arena": "mindscape",
      "obs_dim": 30,
      "action_dim": 8,
      "training_episodes": 290,
      "elo_rating": 1342,
      "samples_tested": 48,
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
      "training_episodes": 594,
      "elo_rating": 1442,
      "samples_tested": 48,
      "max_abs_logit_diff": 5e-07,
      "mean_abs_logit_diff": 1e-07,
      "greedy_argmax_match_pct": 100.0,
      "cpp_mask_violations": 0,
      "ipc_avg_ms": 0.339,
      "status": "PASS"
    },
    {
      "model_file": "data/rl_models/mirror_stage3.json",
      "model_id": "mirror_self_stage3_ppo",
      "arena": "mindscape",
      "obs_dim": 30,
      "action_dim": 8,
      "training_episodes": 826,
      "elo_rating": 1542,
      "samples_tested": 48,
      "max_abs_logit_diff": 7e-07,
      "mean_abs_logit_diff": 1e-07,
      "greedy_argmax_match_pct": 100.0,
      "cpp_mask_violations": 0,
      "ipc_avg_ms": 0.351,
      "status": "PASS"
    },
    {
      "model_file": "data/rl_models/mirror_stage4.json",
      "model_id": "mirror_self_stage4_ppo",
      "arena": "mindscape",
      "obs_dim": 30,
      "action_dim": 8,
      "training_episodes": 1018,
      "elo_rating": 1680,
      "samples_tested": 48,
      "max_abs_logit_diff": 7e-07,
      "mean_abs_logit_diff": 1e-07,
      "greedy_argmax_match_pct": 100.0,
      "cpp_mask_violations": 0,
      "ipc_avg_ms": 0.362,
      "status": "PASS"
    },
    {
      "model_file": "data/rl_models/mirror_stage5.json",
      "model_id": "mirror_self_stage5_ppo",
      "arena": "mindscape",
      "obs_dim": 30,
      "action_dim": 8,
      "training_episodes": 1190,
      "elo_rating": 2057,
      "samples_tested": 48,
      "max_abs_logit_diff": 7e-07,
      "mean_abs_logit_diff": 1e-07,
      "greedy_argmax_match_pct": 100.0,
      "cpp_mask_violations": 0,
      "ipc_avg_ms": 0.357,
      "status": "PASS"
    }
  ],
  "mindscape": {
    "progression": [
      {
        "episodes": 20,
        "wins": 1,
        "losses": 19,
        "draws": 0,
        "win_rate_pct": 5.0,
        "mean_return": -9.554,
        "std_return": 5.543,
        "mean_steps": 74.1,
        "mask_violations": 0,
        "action_stats": {
          "total_actions": 1482,
          "entropy": 1.819,
          "max_entropy": 2.0794,
          "normalized_entropy": 0.8748,
          "dominant_action": "RetreatKite",
          "dominant_pct": 23.1,
          "mode_collapse": false,
          "distribution": {
            "IdleStrafe": {
              "count": 301,
              "pct": 20.3
            },
            "ChaseMelee": {
              "count": 332,
              "pct": 22.4
            },
            "MeleeSlash": {
              "count": 226,
              "pct": 15.2
            },
            "DashEvade": {
              "count": 157,
              "pct": 10.6
            },
            "CastSkill0": {
              "count": 49,
              "pct": 3.3
            },
            "CastSkill1": {
              "count": 47,
              "pct": 3.2
            },
            "CastSkill2": {
              "count": 28,
              "pct": 1.9
            },
            "RetreatKite": {
              "count": 342,
              "pct": 23.1
            }
          }
        },
        "name": "random_baseline",
        "elo_rating": null
      },
      {
        "episodes": 20,
        "wins": 9,
        "losses": 11,
        "draws": 0,
        "win_rate_pct": 45.0,
        "mean_return": 0.035,
        "std_return": 11.343,
        "mean_steps": 141.2,
        "mask_violations": 0,
        "action_stats": {
          "total_actions": 2823,
          "entropy": 1.3022,
          "max_entropy": 2.0794,
          "normalized_entropy": 0.6262,
          "dominant_action": "IdleStrafe",
          "dominant_pct": 45.2,
          "mode_collapse": false,
          "distribution": {
            "IdleStrafe": {
              "count": 1276,
              "pct": 45.2
            },
            "ChaseMelee": {
              "count": 0,
              "pct": 0.0
            },
            "MeleeSlash": {
              "count": 820,
              "pct": 29.0
            },
            "DashEvade": {
              "count": 514,
              "pct": 18.2
            },
            "CastSkill0": {
              "count": 100,
              "pct": 3.5
            },
            "CastSkill1": {
              "count": 68,
              "pct": 2.4
            },
            "CastSkill2": {
              "count": 45,
              "pct": 1.6
            },
            "RetreatKite": {
              "count": 0,
              "pct": 0.0
            }
          }
        },
        "name": "mirror_stage1",
        "elo_rating": 1342
      },
      {
        "episodes": 20,
        "wins": 11,
        "losses": 9,
        "draws": 0,
        "win_rate_pct": 55.0,
        "mean_return": 2.783,
        "std_return": 11.613,
        "mean_steps": 155.0,
        "mask_violations": 0,
        "action_stats": {
          "total_actions": 3100,
          "entropy": 1.2851,
          "max_entropy": 2.0794,
          "normalized_entropy": 0.618,
          "dominant_action": "IdleStrafe",
          "dominant_pct": 46.0,
          "mode_collapse": false,
          "distribution": {
            "IdleStrafe": {
              "count": 1425,
              "pct": 46.0
            },
            "ChaseMelee": {
              "count": 0,
              "pct": 0.0
            },
            "MeleeSlash": {
              "count": 916,
              "pct": 29.5
            },
            "DashEvade": {
              "count": 536,
              "pct": 17.3
            },
            "CastSkill0": {
              "count": 107,
              "pct": 3.5
            },
            "CastSkill1": {
              "count": 71,
              "pct": 2.3
            },
            "CastSkill2": {
              "count": 45,
              "pct": 1.5
            },
            "RetreatKite": {
              "count": 0,
              "pct": 0.0
            }
          }
        },
        "name": "mirror_stage2",
        "elo_rating": 1442
      },
      {
        "episodes": 20,
        "wins": 6,
        "losses": 14,
        "draws": 0,
        "win_rate_pct": 30.0,
        "mean_return": -3.161,
        "std_return": 10.623,
        "mean_steps": 123.5,
        "mask_violations": 0,
        "action_stats": {
          "total_actions": 2471,
          "entropy": 1.3194,
          "max_entropy": 2.0794,
          "normalized_entropy": 0.6345,
          "dominant_action": "IdleStrafe",
          "dominant_pct": 45.0,
          "mode_collapse": false,
          "distribution": {
            "IdleStrafe": {
              "count": 1111,
              "pct": 45.0
            },
            "ChaseMelee": {
              "count": 0,
              "pct": 0.0
            },
            "MeleeSlash": {
              "count": 717,
              "pct": 29.0
            },
            "DashEvade": {
              "count": 438,
              "pct": 17.7
            },
            "CastSkill0": {
              "count": 89,
              "pct": 3.6
            },
            "CastSkill1": {
              "count": 73,
              "pct": 3.0
            },
            "CastSkill2": {
              "count": 43,
              "pct": 1.7
            },
            "RetreatKite": {
              "count": 0,
              "pct": 0.0
            }
          }
        },
        "name": "mirror_stage3",
        "elo_rating": 1542
      },
      {
        "episodes": 20,
        "wins": 7,
        "losses": 13,
        "draws": 0,
        "win_rate_pct": 35.0,
        "mean_return": -2.939,
        "std_return": 10.591,
        "mean_steps": 142.2,
        "mask_violations": 0,
        "action_stats": {
          "total_actions": 2845,
          "entropy": 1.2983,
          "max_entropy": 2.0794,
          "normalized_entropy": 0.6243,
          "dominant_action": "RetreatKite",
          "dominant_pct": 45.7,
          "mode_collapse": false,
          "distribution": {
            "IdleStrafe": {
              "count": 0,
              "pct": 0.0
            },
            "ChaseMelee": {
              "count": 0,
              "pct": 0.0
            },
            "MeleeSlash": {
              "count": 825,
              "pct": 29.0
            },
            "DashEvade": {
              "count": 507,
              "pct": 17.8
            },
            "CastSkill0": {
              "count": 97,
              "pct": 3.4
            },
            "CastSkill1": {
              "count": 71,
              "pct": 2.5
            },
            "CastSkill2": {
              "count": 46,
              "pct": 1.6
            },
            "RetreatKite": {
              "count": 1299,
              "pct": 45.7
            }
          }
        },
        "name": "mirror_stage4",
        "elo_rating": 1680
      },
      {
        "episodes": 20,
        "wins": 11,
        "losses": 9,
        "draws": 0,
        "win_rate_pct": 55.0,
        "mean_return": 1.574,
        "std_return": 11.788,
        "mean_steps": 172.3,
        "mask_violations": 0,
        "action_stats": {
          "total_actions": 3447,
          "entropy": 1.2823,
          "max_entropy": 2.0794,
          "normalized_entropy": 0.6166,
          "dominant_action": "RetreatKite",
          "dominant_pct": 46.0,
          "mode_collapse": false,
          "distribution": {
            "IdleStrafe": {
              "count": 0,
              "pct": 0.0
            },
            "ChaseMelee": {
              "count": 0,
              "pct": 0.0
            },
            "MeleeSlash": {
              "count": 1009,
              "pct": 29.3
            },
            "DashEvade": {
              "count": 611,
              "pct": 17.7
            },
            "CastSkill0": {
              "count": 117,
              "pct": 3.4
            },
            "CastSkill1": {
              "count": 73,
              "pct": 2.1
            },
            "CastSkill2": {
              "count": 51,
              "pct": 1.5
            },
            "RetreatKite": {
              "count": 1586,
              "pct": 46.0
            }
          }
        },
        "name": "mirror_stage5",
        "elo_rating": 2057
      },
      {
        "episodes": 20,
        "wins": 11,
        "losses": 9,
        "draws": 0,
        "win_rate_pct": 55.0,
        "mean_return": 1.574,
        "std_return": 11.788,
        "mean_steps": 172.3,
        "mask_violations": 0,
        "action_stats": {
          "total_actions": 3447,
          "entropy": 1.2823,
          "max_entropy": 2.0794,
          "normalized_entropy": 0.6166,
          "dominant_action": "RetreatKite",
          "dominant_pct": 46.0,
          "mode_collapse": false,
          "distribution": {
            "IdleStrafe": {
              "count": 0,
              "pct": 0.0
            },
            "ChaseMelee": {
              "count": 0,
              "pct": 0.0
            },
            "MeleeSlash": {
              "count": 1009,
              "pct": 29.3
            },
            "DashEvade": {
              "count": 611,
              "pct": 17.7
            },
            "CastSkill0": {
              "count": 117,
              "pct": 3.4
            },
            "CastSkill1": {
              "count": 73,
              "pct": 2.1
            },
            "CastSkill2": {
              "count": 51,
              "pct": 1.5
            },
            "RetreatKite": {
              "count": 1586,
              "pct": 46.0
            }
          }
        },
        "name": "mirror_policy",
        "elo_rating": 2057
      }
    ],
    "head_to_head": [
      {
        "episodes": 20,
        "wins": 4,
        "losses": 2,
        "draws": 14,
        "win_rate_pct": 55.0,
        "mean_return": -7.37,
        "std_return": 1.08,
        "mean_steps": 360.0,
        "mask_violations": 0,
        "action_stats": {
          "total_actions": 7200,
          "entropy": 1.2578,
          "max_entropy": 2.0794,
          "normalized_entropy": 0.6049,
          "dominant_action": "RetreatKite",
          "dominant_pct": 45.3,
          "mode_collapse": false,
          "distribution": {
            "IdleStrafe": {
              "count": 0,
              "pct": 0.0
            },
            "ChaseMelee": {
              "count": 0,
              "pct": 0.0
            },
            "MeleeSlash": {
              "count": 2109,
              "pct": 29.3
            },
            "DashEvade": {
              "count": 1416,
              "pct": 19.7
            },
            "CastSkill0": {
              "count": 225,
              "pct": 3.1
            },
            "CastSkill1": {
              "count": 110,
              "pct": 1.5
            },
            "CastSkill2": {
              "count": 75,
              "pct": 1.0
            },
            "RetreatKite": {
              "count": 3265,
              "pct": 45.3
            }
          }
        },
        "matchup": "mirror_policy vs mirror_stage1"
      },
      {
        "episodes": 20,
        "wins": 2,
        "losses": 4,
        "draws": 14,
        "win_rate_pct": 45.0,
        "mean_return": -8.268,
        "std_return": 1.975,
        "mean_steps": 349.2,
        "mask_violations": 0,
        "action_stats": {
          "total_actions": 6984,
          "entropy": 1.2593,
          "max_entropy": 2.0794,
          "normalized_entropy": 0.6056,
          "dominant_action": "RetreatKite",
          "dominant_pct": 45.4,
          "mode_collapse": false,
          "distribution": {
            "IdleStrafe": {
              "count": 0,
              "pct": 0.0
            },
            "ChaseMelee": {
              "count": 0,
              "pct": 0.0
            },
            "MeleeSlash": {
              "count": 2042,
              "pct": 29.2
            },
            "DashEvade": {
              "count": 1370,
              "pct": 19.6
            },
            "CastSkill0": {
              "count": 219,
              "pct": 3.1
            },
            "CastSkill1": {
              "count": 108,
              "pct": 1.5
            },
            "CastSkill2": {
              "count": 75,
              "pct": 1.1
            },
            "RetreatKite": {
              "count": 3170,
              "pct": 45.4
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
        "episodes": 20,
        "wins": 0,
        "losses": 20,
        "draws": 0,
        "win_rate_pct": 0.0,
        "mean_return": -12.881,
        "std_return": 0.207,
        "mean_steps": 68.6,
        "mask_violations": 0,
        "action_stats": {
          "total_actions": 1372,
          "entropy": 0.161,
          "max_entropy": 2.0794,
          "normalized_entropy": 0.0774,
          "dominant_action": "IdleReposition",
          "dominant_pct": 96.9,
          "mode_collapse": true,
          "distribution": {
            "IdleReposition": {
              "count": 1329,
              "pct": 96.9
            },
            "ChaseAStar": {
              "count": 0,
              "pct": 0.0
            },
            "MeleeSlam": {
              "count": 0,
              "pct": 0.0
            },
            "FireballRing": {
              "count": 0,
              "pct": 0.0
            },
            "AoeTelegraph": {
              "count": 0,
              "pct": 0.0
            },
            "ChargeDash": {
              "count": 0,
              "pct": 0.0
            },
            "SummonMinions": {
              "count": 23,
              "pct": 1.7
            },
            "EnrageRoar": {
              "count": 20,
              "pct": 1.5
            }
          }
        },
        "opponent": "heuristic_lv4"
      },
      {
        "episodes": 20,
        "wins": 6,
        "losses": 5,
        "draws": 9,
        "win_rate_pct": 52.5,
        "mean_return": -13.109,
        "std_return": 0.974,
        "mean_steps": 360.0,
        "mask_violations": 0,
        "action_stats": {
          "total_actions": 7200,
          "entropy": 0.192,
          "max_entropy": 2.0794,
          "normalized_entropy": 0.0923,
          "dominant_action": "IdleReposition",
          "dominant_pct": 96.5,
          "mode_collapse": true,
          "distribution": {
            "IdleReposition": {
              "count": 6945,
              "pct": 96.5
            },
            "ChaseAStar": {
              "count": 0,
              "pct": 0.0
            },
            "MeleeSlam": {
              "count": 0,
              "pct": 0.0
            },
            "FireballRing": {
              "count": 91,
              "pct": 1.3
            },
            "AoeTelegraph": {
              "count": 84,
              "pct": 1.2
            },
            "ChargeDash": {
              "count": 0,
              "pct": 0.0
            },
            "SummonMinions": {
              "count": 80,
              "pct": 1.1
            },
            "EnrageRoar": {
              "count": 0,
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
      "before_top_action": "CastSkill0",
      "before_top_pct": 33.2,
      "after_top_action": "CastSkill0",
      "after_top_pct": 33.2,
      "l1_policy_shift": 0.0013,
      "responsive": false,
      "watch_actions": {
        "DashEvade": {
          "before_pct": 23.2,
          "after_pct": 23.1,
          "delta_pct": -0.1
        },
        "RetreatKite": {
          "before_pct": 1.5,
          "after_pct": 1.5,
          "delta_pct": 0.0
        },
        "IdleStrafe": {
          "before_pct": 0.9,
          "after_pct": 1.0,
          "delta_pct": 0.0
        }
      }
    },
    {
      "id": "mirror_telegraph_danger",
      "arena": "mindscape",
      "title": "예고 장판 위험 구역 반응 (zone_in_danger 0→1)",
      "before_top_action": "CastSkill0",
      "before_top_pct": 33.2,
      "after_top_action": "CastSkill0",
      "after_top_pct": 33.4,
      "l1_policy_shift": 0.0029,
      "responsive": false,
      "watch_actions": {
        "DashEvade": {
          "before_pct": 23.2,
          "after_pct": 23.3,
          "delta_pct": 0.1
        },
        "RetreatKite": {
          "before_pct": 1.5,
          "after_pct": 1.4,
          "delta_pct": -0.0
        },
        "ChaseMelee": {
          "before_pct": 0.4,
          "after_pct": 0.4,
          "delta_pct": -0.0
        }
      }
    },
    {
      "id": "mirror_low_hp_recovery",
      "arena": "mindscape",
      "title": "저체력 회복/방어 반응 (self_hp 80%→18%)",
      "before_top_action": "CastSkill0",
      "before_top_pct": 33.2,
      "after_top_action": "CastSkill0",
      "after_top_pct": 33.4,
      "l1_policy_shift": 0.003,
      "responsive": false,
      "watch_actions": {
        "CastSkill2": {
          "before_pct": 5.6,
          "after_pct": 5.6,
          "delta_pct": -0.0
        },
        "DashEvade": {
          "before_pct": 23.2,
          "after_pct": 23.3,
          "delta_pct": 0.1
        },
        "RetreatKite": {
          "before_pct": 1.5,
          "after_pct": 1.4,
          "delta_pct": -0.0
        }
      }
    },
    {
      "id": "mirror_range_adaptation",
      "arena": "mindscape",
      "title": "교전 거리 적응 (원거리 294px → 근접 35px)",
      "before_top_action": "CastSkill0",
      "before_top_pct": 32.8,
      "after_top_action": "CastSkill0",
      "after_top_pct": 33.3,
      "l1_policy_shift": 0.0071,
      "responsive": false,
      "watch_actions": {
        "MeleeSlash": {
          "before_pct": 3.1,
          "after_pct": 3.0,
          "delta_pct": -0.1
        },
        "CastSkill0": {
          "before_pct": 32.8,
          "after_pct": 33.3,
          "delta_pct": 0.6
        },
        "ChaseMelee": {
          "before_pct": 0.4,
          "after_pct": 0.4,
          "delta_pct": -0.1
        }
      }
    },
    {
      "id": "mirror_wall_awareness",
      "arena": "mindscape",
      "title": "벽/구석 인지 반응 (wall_N/S/W 1.0→0.05)",
      "before_top_action": "CastSkill0",
      "before_top_pct": 33.2,
      "after_top_action": "CastSkill0",
      "after_top_pct": 32.2,
      "l1_policy_shift": 0.0165,
      "responsive": false,
      "watch_actions": {
        "ChaseMelee": {
          "before_pct": 0.4,
          "after_pct": 0.5,
          "delta_pct": 0.1
        },
        "DashEvade": {
          "before_pct": 23.2,
          "after_pct": 22.9,
          "delta_pct": -0.3
        },
        "RetreatKite": {
          "before_pct": 1.5,
          "after_pct": 1.8,
          "delta_pct": 0.3
        }
      }
    },
    {
      "id": "boss_range_adaptation",
      "arena": "boss",
      "title": "보스 거리 적응 (원거리 234px → 근접 50px)",
      "before_top_action": "SummonMinions",
      "before_top_pct": 24.2,
      "after_top_action": "SummonMinions",
      "after_top_pct": 24.0,
      "l1_policy_shift": 0.0067,
      "responsive": false,
      "watch_actions": {
        "MeleeSlam": {
          "before_pct": 8.7,
          "after_pct": 8.6,
          "delta_pct": -0.1
        },
        "FireballRing": {
          "before_pct": 14.7,
          "after_pct": 14.8,
          "delta_pct": 0.1
        },
        "ChargeDash": {
          "before_pct": 8.1,
          "after_pct": 8.0,
          "delta_pct": -0.1
        }
      }
    },
    {
      "id": "boss_enrage_readiness",
      "arena": "boss",
      "title": "보스 저체력 광폭화 인지 (hp 85%→42%, can_enrage=1)",
      "before_top_action": "SummonMinions",
      "before_top_pct": 21.3,
      "after_top_action": "EnrageRoar",
      "after_top_pct": 21.3,
      "l1_policy_shift": 0.0149,
      "responsive": false,
      "watch_actions": {
        "EnrageRoar": {
          "before_pct": 19.8,
          "after_pct": 21.3,
          "delta_pct": 1.5
        },
        "AoeTelegraph": {
          "before_pct": 15.7,
          "after_pct": 15.4,
          "delta_pct": -0.3
        },
        "FireballRing": {
          "before_pct": 12.9,
          "after_pct": 12.8,
          "delta_pct": -0.1
        }
      }
    }
  ]
}
```
<!-- RL_EVAL_REPORT_JSON_END -->

</details>
