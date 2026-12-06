# 장백비록 Track C: MAP-Elites + RL Playtesting 신규 스킬 탐색 리포트

> **생성 시각**: `2026-12-06 21:32:54` | **탐색 후보**: `35종` | **채워진 행동 격자**: `9/9칸` | **플레이테스터**: `data/rl_models/mirror_policy.json`

기존 캐릭터·몬스터 스펙을 고정한 상태에서 **원자 효과 문법 + 파워 예산 규칙**으로 조합한 후보 스킬들을 `JangbaekRPG.exe --rl-env`의 `register_skill`로 동적 주입하고, 실제 C++ 전투 물리로 평가한 결과입니다. 단순 최강(OP)이 아니라 **적정 승률(52% 근방) · 실사용 빈도 · 결판성 · 행동 차별성**이 높은 조합을 선발합니다.

## 1. 3×3 MAP-Elites 스킬 니치 격자 (전달 계열 × 전술 역할)

| 전달 계열 \ 전술 역할 | 순수 화력 (Offense) | 군중제어/견제 (CC & Tempo) | 생존/버프 (Sustain & Buff) |
| :--- | :---: | :---: | :---: |
| **근접/범위 (Melee AoE)** | **`melee_aoe+none`**<br>적합도 `0.87` · 승률 `60%`<br>`17 MP` / `3.33s` | **`melee_aoe+stun`**<br>적합도 `0.75` · 승률 `35%`<br>`39 MP` / `7.79s` | **`melee_aoe+buff_atk`**<br>적합도 `0.98` · 승률 `50%`<br>`29 MP` / `5.55s` |
| **돌진/기동 (Dash Strike)** | **`dash_strike+none`**<br>적합도 `0.45` · 승률 `0%`<br>`24 MP` / `4.68s` | **`dash_strike+stun`**<br>적합도 `0.79` · 승률 `35%`<br>`24 MP` / `4.59s` | **`dash_strike+shield`**<br>적합도 `0.64` · 승률 `40%`<br>`39 ENERGY` / `7.9s` |
| **원거리/장판 (Ranged & Zone)** | **`projectile_fan+none`**<br>적합도 `0.98` · 승률 `50%`<br>`16 ENERGY` / `3.18s` | **`telegraph_zone+buff_speed`**<br>적합도 `0.72` · 승률 `45%`<br>`37 ENERGY` / `7.55s` | **`telegraph_zone+restore_resource`**<br>적합도 `0.80` · 승률 `55%`<br>`27 ENERGY` / `5.32s` |

## 2. 상위 유망 신규 스킬 후보 (채택 검토용)

| 순위 | 후보 ID | 전달 방식 + 보조 효과 | 계열 | 코스트 / 쿨 | 승률 | 평균 거리 | 평균 스텝 | 시전/판 | 종합 적합도 |
| :---: | :--- | :--- | :---: | :---: | :---: | :---: | :---: | :---: | :---: |
| 1 | `gen_sk_03_proj_none` | `projectile_fan + none` (Light) | `dosul` | `16 ENERGY` / `3.18s` | **50.0%** | `168px` | `246` | `5.3회` | **`0.977`** |
| 2 | `gen_sk_23_mele_buff` | `melee_aoe + buff_atk` (Standard) | `martial` | `29 MP` / `5.55s` | **50.0%** | `151px` | `233` | `5.3회` | **`0.977`** |
| 3 | `gen_sk_00_mele_none` | `melee_aoe + none` (Light) | `martial` | `17 MP` / `3.33s` | **60.0%** | `150px` | `251` | `8.3회` | **`0.868`** |
| 4 | `gen_sk_33_tele_rest` | `telegraph_zone + restore_resource` (Standard) | `dosul` | `27 ENERGY` / `5.32s` | **55.0%** | `165px` | `216` | `2.0회` | **`0.798`** |
| 5 | `gen_sk_06_dash_stun` | `dash_strike + stun` (Light) | `martial` | `24 MP` / `4.59s` | **35.0%** | `149px` | `269` | `6.7회` | **`0.785`** |
| 6 | `gen_sk_05_mele_stun` | `melee_aoe + stun` (Heavy) | `martial` | `39 MP` / `7.79s` | **35.0%** | `153px` | `233` | `3.8회` | **`0.745`** |
| 7 | `gen_sk_25_tele_buff` | `telegraph_zone + buff_speed` (Heavy) | `dosul` | `37 ENERGY` / `7.55s` | **45.0%** | `164px` | `228` | `1.0회` | **`0.721`** |
| 8 | `gen_sk_11_dash_shie` | `dash_strike + shield` (Heavy) | `dosul` | `39 ENERGY` / `7.9s` | **40.0%** | `156px` | `243` | `1.0회` | **`0.644`** |
| 9 | `gen_sk_01_dash_none` | `dash_strike + none` (Standard) | `martial` | `24 MP` / `4.68s` | **0.0%** | `144px` | `257` | `6.3회` | **`0.450`** |

## 3. 최상위 3종 스킬 파이프라인 JSON (기획 브랜딩 후 `data/skills.json` 편입 가능)

### 후보 #1: `gen_sk_03_proj_none` (적합도 `0.977`, 승률 `50.0%`)
```json
{
  "id": "gen_sk_03_proj_none",
  "name": "[탐색안#03] projectile_fan+none (Light)",
  "school": "dosul",
  "kind": "active",
  "passive_trigger": "none",
  "description": "MAP-Elites 자동 생성 후보 (projectile_fan + none, 예산 16.2)",
  "icon_art_id": 603,
  "cost_type": "energy",
  "cost_amount": 16,
  "cooldown": 3.18,
  "unlock_level": 1,
  "cast_glyph": "星",
  "effects": [
    {
      "type": "spawn_projectile",
      "target": "facing",
      "count": 3,
      "spread_deg": 34.0,
      "speed": 190.0,
      "atk_multiplier": 0.75,
      "art_id": 603,
      "on_hit": []
    }
  ]
}
```

### 후보 #2: `gen_sk_23_mele_buff` (적합도 `0.977`, 승률 `50.0%`)
```json
{
  "id": "gen_sk_23_mele_buff",
  "name": "[탐색안#23] melee_aoe+buff_atk (Standard)",
  "school": "martial",
  "kind": "active",
  "passive_trigger": "none",
  "description": "MAP-Elites 자동 생성 후보 (melee_aoe + buff_atk, 예산 31.6)",
  "icon_art_id": 602,
  "cost_type": "mp",
  "cost_amount": 29,
  "cooldown": 5.55,
  "unlock_level": 1,
  "cast_glyph": "",
  "effects": [
    {
      "type": "vfx",
      "art_id": 602,
      "scale": 3.2,
      "duration": 0.3,
      "tint": [
        255,
        220,
        120,
        230
      ]
    },
    {
      "type": "damage_aoe",
      "target": "caster_aoe",
      "radius": 96.0,
      "atk_multiplier": 1.65,
      "knockback": 210.0
    },
    {
      "type": "buff_stat",
      "target": "self",
      "stat": "atk",
      "multiplier": 1.25,
      "duration": 4.5
    }
  ]
}
```

### 후보 #3: `gen_sk_00_mele_none` (적합도 `0.868`, 승률 `60.0%`)
```json
{
  "id": "gen_sk_00_mele_none",
  "name": "[탐색안#00] melee_aoe+none (Light)",
  "school": "martial",
  "kind": "active",
  "passive_trigger": "none",
  "description": "MAP-Elites 자동 생성 후보 (melee_aoe + none, 예산 17.8)",
  "icon_art_id": 602,
  "cost_type": "mp",
  "cost_amount": 17,
  "cooldown": 3.33,
  "unlock_level": 1,
  "cast_glyph": "",
  "effects": [
    {
      "type": "vfx",
      "art_id": 602,
      "scale": 3.2,
      "duration": 0.3,
      "tint": [
        255,
        220,
        120,
        230
      ]
    },
    {
      "type": "damage_aoe",
      "target": "caster_aoe",
      "radius": 68.0,
      "atk_multiplier": 1.4,
      "knockback": 210.0
    }
  ]
}
```

---

<details>
<summary>🤖 LLM / 자동화용 정규 JSON 데이터 (jangbaek_skill_discovery_v1)</summary>

<!-- RL_SKILL_DISCOVERY_JSON_BEGIN -->
```json
{
  "schema_version": "jangbaek_skill_discovery_v1",
  "meta": {
    "generated_at": "2026-12-06 21:32:54",
    "candidates_evaluated": 35,
    "episodes_per_candidate": 10,
    "filled_cells": 9,
    "playtester_model": "data/rl_models/mirror_policy.json",
    "elapsed_sec": 37.41
  },
  "map_elites_archive": {
    "0_0": {
      "spec": {
        "id": "gen_sk_00_mele_none",
        "name": "[탐색안#00] melee_aoe+none (Light)",
        "school": "martial",
        "kind": "active",
        "passive_trigger": "none",
        "description": "MAP-Elites 자동 생성 후보 (melee_aoe + none, 예산 17.8)",
        "icon_art_id": 602,
        "cost_type": "mp",
        "cost_amount": 17,
        "cooldown": 3.33,
        "unlock_level": 1,
        "cast_glyph": "",
        "effects": [
          {
            "type": "vfx",
            "art_id": 602,
            "scale": 3.2,
            "duration": 0.3,
            "tint": [
              255,
              220,
              120,
              230
            ]
          },
          {
            "type": "damage_aoe",
            "target": "caster_aoe",
            "radius": 68.0,
            "atk_multiplier": 1.4,
            "knockback": 210.0
          }
        ]
      },
      "meta": {
        "delivery": "melee_aoe",
        "secondary": "none",
        "tier": "Light",
        "power_budget": 17.76,
        "school": "martial",
        "cost": "17 MP",
        "cooldown": 3.33
      },
      "eval": {
        "episodes": 10,
        "wins": 5,
        "losses": 3,
        "draws": 2,
        "win_rate_pct": 60.0,
        "mean_return": 2.47,
        "avg_dist_px": 149.6,
        "avg_steps": 251.3,
        "casts_per_ep": 8.3,
        "fitness": 0.8683,
        "delivery_bin": 0,
        "role_bin": 0
      }
    },
    "1_0": {
      "spec": {
        "id": "gen_sk_01_dash_none",
        "name": "[탐색안#01] dash_strike+none (Standard)",
        "school": "martial",
        "kind": "active",
        "passive_trigger": "none",
        "description": "MAP-Elites 자동 생성 후보 (dash_strike + none, 예산 24.7)",
        "icon_art_id": 602,
        "cost_type": "mp",
        "cost_amount": 24,
        "cooldown": 4.68,
        "unlock_level": 1,
        "cast_glyph": "",
        "effects": [
          {
            "type": "dash_impulse",
            "target": "self",
            "speed": 420.0,
            "duration": 0.25
          },
          {
            "type": "damage_aoe",
            "target": "caster_aoe",
            "radius": 72.0,
            "atk_multiplier": 1.45,
            "knockback": 180.0
          }
        ]
      },
      "meta": {
        "delivery": "dash_strike",
        "secondary": "none",
        "tier": "Standard",
        "power_budget": 24.68,
        "school": "martial",
        "cost": "24 MP",
        "cooldown": 4.68
      },
      "eval": {
        "episodes": 10,
        "wins": 0,
        "losses": 10,
        "draws": 0,
        "win_rate_pct": 0.0,
        "mean_return": -5.68,
        "avg_dist_px": 144.2,
        "avg_steps": 256.9,
        "casts_per_ep": 6.3,
        "fitness": 0.45,
        "delivery_bin": 1,
        "role_bin": 0
      }
    },
    "2_0": {
      "spec": {
        "id": "gen_sk_03_proj_none",
        "name": "[탐색안#03] projectile_fan+none (Light)",
        "school": "dosul",
        "kind": "active",
        "passive_trigger": "none",
        "description": "MAP-Elites 자동 생성 후보 (projectile_fan + none, 예산 16.2)",
        "icon_art_id": 603,
        "cost_type": "energy",
        "cost_amount": 16,
        "cooldown": 3.18,
        "unlock_level": 1,
        "cast_glyph": "星",
        "effects": [
          {
            "type": "spawn_projectile",
            "target": "facing",
            "count": 3,
            "spread_deg": 34.0,
            "speed": 190.0,
            "atk_multiplier": 0.75,
            "art_id": 603,
            "on_hit": []
          }
        ]
      },
      "meta": {
        "delivery": "projectile_fan",
        "secondary": "none",
        "tier": "Light",
        "power_budget": 16.2,
        "school": "dosul",
        "cost": "16 ENERGY",
        "cooldown": 3.18
      },
      "eval": {
        "episodes": 10,
        "wins": 5,
        "losses": 5,
        "draws": 0,
        "win_rate_pct": 50.0,
        "mean_return": -0.21,
        "avg_dist_px": 167.9,
        "avg_steps": 245.9,
        "casts_per_ep": 5.3,
        "fitness": 0.9771,
        "delivery_bin": 2,
        "role_bin": 0
      }
    },
    "0_1": {
      "spec": {
        "id": "gen_sk_05_mele_stun",
        "name": "[탐색안#05] melee_aoe+stun (Heavy)",
        "school": "martial",
        "kind": "active",
        "passive_trigger": "none",
        "description": "MAP-Elites 자동 생성 후보 (melee_aoe + stun, 예산 37.5)",
        "icon_art_id": 602,
        "cost_type": "mp",
        "cost_amount": 39,
        "cooldown": 7.79,
        "unlock_level": 1,
        "cast_glyph": "",
        "effects": [
          {
            "type": "vfx",
            "art_id": 602,
            "scale": 3.2,
            "duration": 0.3,
            "tint": [
              255,
              220,
              120,
              230
            ]
          },
          {
            "type": "damage_aoe",
            "target": "caster_aoe",
            "radius": 96.0,
            "atk_multiplier": 2.06,
            "knockback": 210.0
          },
          {
            "type": "stun",
            "target": "caster_aoe",
            "radius": 84.0,
            "duration": 1.19
          }
        ]
      },
      "meta": {
        "delivery": "melee_aoe",
        "secondary": "stun",
        "tier": "Heavy",
        "power_budget": 37.54,
        "school": "martial",
        "cost": "39 MP",
        "cooldown": 7.79
      },
      "eval": {
        "episodes": 10,
        "wins": 2,
        "losses": 5,
        "draws": 3,
        "win_rate_pct": 35.0,
        "mean_return": -3.56,
        "avg_dist_px": 153.2,
        "avg_steps": 232.9,
        "casts_per_ep": 3.8,
        "fitness": 0.7452,
        "delivery_bin": 0,
        "role_bin": 1
      }
    },
    "1_1": {
      "spec": {
        "id": "gen_sk_06_dash_stun",
        "name": "[탐색안#06] dash_strike+stun (Light)",
        "school": "martial",
        "kind": "active",
        "passive_trigger": "none",
        "description": "MAP-Elites 자동 생성 후보 (dash_strike + stun, 예산 30.6)",
        "icon_art_id": 602,
        "cost_type": "mp",
        "cost_amount": 24,
        "cooldown": 4.59,
        "unlock_level": 1,
        "cast_glyph": "",
        "effects": [
          {
            "type": "dash_impulse",
            "target": "self",
            "speed": 420.0,
            "duration": 0.25
          },
          {
            "type": "damage_aoe",
            "target": "caster_aoe",
            "radius": 72.0,
            "atk_multiplier": 1.23,
            "knockback": 180.0
          },
          {
            "type": "stun",
            "target": "caster_aoe",
            "radius": 84.0,
            "duration": 0.81
          }
        ]
      },
      "meta": {
        "delivery": "dash_strike",
        "secondary": "stun",
        "tier": "Light",
        "power_budget": 30.64,
        "school": "martial",
        "cost": "24 MP",
        "cooldown": 4.59
      },
      "eval": {
        "episodes": 10,
        "wins": 3,
        "losses": 6,
        "draws": 1,
        "win_rate_pct": 35.0,
        "mean_return": -0.67,
        "avg_dist_px": 149.0,
        "avg_steps": 268.8,
        "casts_per_ep": 6.7,
        "fitness": 0.7852,
        "delivery_bin": 1,
        "role_bin": 1
      }
    },
    "2_1": {
      "spec": {
        "id": "gen_sk_25_tele_buff",
        "name": "[탐색안#25] telegraph_zone+buff_speed (Heavy)",
        "school": "dosul",
        "kind": "active",
        "passive_trigger": "none",
        "description": "MAP-Elites 자동 생성 후보 (telegraph_zone + buff_speed, 예산 36.1)",
        "icon_art_id": 603,
        "cost_type": "energy",
        "cost_amount": 37,
        "cooldown": 7.55,
        "unlock_level": 1,
        "cast_glyph": "雷",
        "effects": [
          {
            "type": "spawn_zone",
            "target": "target_pos",
            "radius": 68.0,
            "duration": 0.85,
            "atk_multiplier": 2.31,
            "on_explode": []
          },
          {
            "type": "buff_stat",
            "target": "self",
            "stat": "speed",
            "multiplier": 1.28,
            "duration": 3.5
          }
        ]
      },
      "meta": {
        "delivery": "telegraph_zone",
        "secondary": "buff_speed",
        "tier": "Heavy",
        "power_budget": 36.06,
        "school": "dosul",
        "cost": "37 ENERGY",
        "cooldown": 7.55
      },
      "eval": {
        "episodes": 10,
        "wins": 4,
        "losses": 5,
        "draws": 1,
        "win_rate_pct": 45.0,
        "mean_return": 2.29,
        "avg_dist_px": 164.5,
        "avg_steps": 228.2,
        "casts_per_ep": 1.0,
        "fitness": 0.7212,
        "delivery_bin": 2,
        "role_bin": 1
      }
    },
    "0_2": {
      "spec": {
        "id": "gen_sk_23_mele_buff",
        "name": "[탐색안#23] melee_aoe+buff_atk (Standard)",
        "school": "martial",
        "kind": "active",
        "passive_trigger": "none",
        "description": "MAP-Elites 자동 생성 후보 (melee_aoe + buff_atk, 예산 31.6)",
        "icon_art_id": 602,
        "cost_type": "mp",
        "cost_amount": 29,
        "cooldown": 5.55,
        "unlock_level": 1,
        "cast_glyph": "",
        "effects": [
          {
            "type": "vfx",
            "art_id": 602,
            "scale": 3.2,
            "duration": 0.3,
            "tint": [
              255,
              220,
              120,
              230
            ]
          },
          {
            "type": "damage_aoe",
            "target": "caster_aoe",
            "radius": 96.0,
            "atk_multiplier": 1.65,
            "knockback": 210.0
          },
          {
            "type": "buff_stat",
            "target": "self",
            "stat": "atk",
            "multiplier": 1.25,
            "duration": 4.5
          }
        ]
      },
      "meta": {
        "delivery": "melee_aoe",
        "secondary": "buff_atk",
        "tier": "Standard",
        "power_budget": 31.62,
        "school": "martial",
        "cost": "29 MP",
        "cooldown": 5.55
      },
      "eval": {
        "episodes": 10,
        "wins": 5,
        "losses": 5,
        "draws": 0,
        "win_rate_pct": 50.0,
        "mean_return": -3.68,
        "avg_dist_px": 150.9,
        "avg_steps": 232.9,
        "casts_per_ep": 5.3,
        "fitness": 0.9771,
        "delivery_bin": 0,
        "role_bin": 2
      }
    },
    "1_2": {
      "spec": {
        "id": "gen_sk_11_dash_shie",
        "name": "[탐색안#11] dash_strike+shield (Heavy)",
        "school": "dosul",
        "kind": "active",
        "passive_trigger": "none",
        "description": "MAP-Elites 자동 생성 후보 (dash_strike + shield, 예산 38.2)",
        "icon_art_id": 603,
        "cost_type": "energy",
        "cost_amount": 39,
        "cooldown": 7.9,
        "unlock_level": 1,
        "cast_glyph": "疾",
        "effects": [
          {
            "type": "dash_impulse",
            "target": "self",
            "speed": 420.0,
            "duration": 0.25
          },
          {
            "type": "damage_aoe",
            "target": "caster_aoe",
            "radius": 72.0,
            "atk_multiplier": 1.81,
            "knockback": 180.0
          },
          {
            "type": "shield",
            "target": "self",
            "flat_amount": 52,
            "duration": 4.5
          }
        ]
      },
      "meta": {
        "delivery": "dash_strike",
        "secondary": "shield",
        "tier": "Heavy",
        "power_budget": 38.17,
        "school": "dosul",
        "cost": "39 ENERGY",
        "cooldown": 7.9
      },
      "eval": {
        "episodes": 10,
        "wins": 3,
        "losses": 5,
        "draws": 2,
        "win_rate_pct": 40.0,
        "mean_return": 0.17,
        "avg_dist_px": 156.3,
        "avg_steps": 242.9,
        "casts_per_ep": 1.0,
        "fitness": 0.6439,
        "delivery_bin": 1,
        "role_bin": 2
      }
    },
    "2_2": {
      "spec": {
        "id": "gen_sk_33_tele_rest",
        "name": "[탐색안#33] telegraph_zone+restore_resource (Standard)",
        "school": "dosul",
        "kind": "active",
        "passive_trigger": "none",
        "description": "MAP-Elites 자동 생성 후보 (telegraph_zone + restore_resource, 예산 29.8)",
        "icon_art_id": 603,
        "cost_type": "energy",
        "cost_amount": 27,
        "cooldown": 5.32,
        "unlock_level": 1,
        "cast_glyph": "雷",
        "effects": [
          {
            "type": "spawn_zone",
            "target": "target_pos",
            "radius": 68.0,
            "duration": 0.85,
            "atk_multiplier": 1.85,
            "on_explode": []
          },
          {
            "type": "restore_resource",
            "target": "self",
            "cost_type": "mp",
            "flat_amount": 20
          }
        ]
      },
      "meta": {
        "delivery": "telegraph_zone",
        "secondary": "restore_resource",
        "tier": "Standard",
        "power_budget": 29.78,
        "school": "dosul",
        "cost": "27 ENERGY",
        "cooldown": 5.32
      },
      "eval": {
        "episodes": 10,
        "wins": 4,
        "losses": 3,
        "draws": 3,
        "win_rate_pct": 55.0,
        "mean_return": 2.28,
        "avg_dist_px": 165.2,
        "avg_steps": 216.5,
        "casts_per_ep": 2.0,
        "fitness": 0.7985,
        "delivery_bin": 2,
        "role_bin": 2
      }
    }
  },
  "top_discovered_skills": [
    {
      "spec": {
        "id": "gen_sk_03_proj_none",
        "name": "[탐색안#03] projectile_fan+none (Light)",
        "school": "dosul",
        "kind": "active",
        "passive_trigger": "none",
        "description": "MAP-Elites 자동 생성 후보 (projectile_fan + none, 예산 16.2)",
        "icon_art_id": 603,
        "cost_type": "energy",
        "cost_amount": 16,
        "cooldown": 3.18,
        "unlock_level": 1,
        "cast_glyph": "星",
        "effects": [
          {
            "type": "spawn_projectile",
            "target": "facing",
            "count": 3,
            "spread_deg": 34.0,
            "speed": 190.0,
            "atk_multiplier": 0.75,
            "art_id": 603,
            "on_hit": []
          }
        ]
      },
      "meta": {
        "delivery": "projectile_fan",
        "secondary": "none",
        "tier": "Light",
        "power_budget": 16.2,
        "school": "dosul",
        "cost": "16 ENERGY",
        "cooldown": 3.18
      },
      "eval": {
        "episodes": 10,
        "wins": 5,
        "losses": 5,
        "draws": 0,
        "win_rate_pct": 50.0,
        "mean_return": -0.21,
        "avg_dist_px": 167.9,
        "avg_steps": 245.9,
        "casts_per_ep": 5.3,
        "fitness": 0.9771,
        "delivery_bin": 2,
        "role_bin": 0
      }
    },
    {
      "spec": {
        "id": "gen_sk_23_mele_buff",
        "name": "[탐색안#23] melee_aoe+buff_atk (Standard)",
        "school": "martial",
        "kind": "active",
        "passive_trigger": "none",
        "description": "MAP-Elites 자동 생성 후보 (melee_aoe + buff_atk, 예산 31.6)",
        "icon_art_id": 602,
        "cost_type": "mp",
        "cost_amount": 29,
        "cooldown": 5.55,
        "unlock_level": 1,
        "cast_glyph": "",
        "effects": [
          {
            "type": "vfx",
            "art_id": 602,
            "scale": 3.2,
            "duration": 0.3,
            "tint": [
              255,
              220,
              120,
              230
            ]
          },
          {
            "type": "damage_aoe",
            "target": "caster_aoe",
            "radius": 96.0,
            "atk_multiplier": 1.65,
            "knockback": 210.0
          },
          {
            "type": "buff_stat",
            "target": "self",
            "stat": "atk",
            "multiplier": 1.25,
            "duration": 4.5
          }
        ]
      },
      "meta": {
        "delivery": "melee_aoe",
        "secondary": "buff_atk",
        "tier": "Standard",
        "power_budget": 31.62,
        "school": "martial",
        "cost": "29 MP",
        "cooldown": 5.55
      },
      "eval": {
        "episodes": 10,
        "wins": 5,
        "losses": 5,
        "draws": 0,
        "win_rate_pct": 50.0,
        "mean_return": -3.68,
        "avg_dist_px": 150.9,
        "avg_steps": 232.9,
        "casts_per_ep": 5.3,
        "fitness": 0.9771,
        "delivery_bin": 0,
        "role_bin": 2
      }
    },
    {
      "spec": {
        "id": "gen_sk_00_mele_none",
        "name": "[탐색안#00] melee_aoe+none (Light)",
        "school": "martial",
        "kind": "active",
        "passive_trigger": "none",
        "description": "MAP-Elites 자동 생성 후보 (melee_aoe + none, 예산 17.8)",
        "icon_art_id": 602,
        "cost_type": "mp",
        "cost_amount": 17,
        "cooldown": 3.33,
        "unlock_level": 1,
        "cast_glyph": "",
        "effects": [
          {
            "type": "vfx",
            "art_id": 602,
            "scale": 3.2,
            "duration": 0.3,
            "tint": [
              255,
              220,
              120,
              230
            ]
          },
          {
            "type": "damage_aoe",
            "target": "caster_aoe",
            "radius": 68.0,
            "atk_multiplier": 1.4,
            "knockback": 210.0
          }
        ]
      },
      "meta": {
        "delivery": "melee_aoe",
        "secondary": "none",
        "tier": "Light",
        "power_budget": 17.76,
        "school": "martial",
        "cost": "17 MP",
        "cooldown": 3.33
      },
      "eval": {
        "episodes": 10,
        "wins": 5,
        "losses": 3,
        "draws": 2,
        "win_rate_pct": 60.0,
        "mean_return": 2.47,
        "avg_dist_px": 149.6,
        "avg_steps": 251.3,
        "casts_per_ep": 8.3,
        "fitness": 0.8683,
        "delivery_bin": 0,
        "role_bin": 0
      }
    },
    {
      "spec": {
        "id": "gen_sk_33_tele_rest",
        "name": "[탐색안#33] telegraph_zone+restore_resource (Standard)",
        "school": "dosul",
        "kind": "active",
        "passive_trigger": "none",
        "description": "MAP-Elites 자동 생성 후보 (telegraph_zone + restore_resource, 예산 29.8)",
        "icon_art_id": 603,
        "cost_type": "energy",
        "cost_amount": 27,
        "cooldown": 5.32,
        "unlock_level": 1,
        "cast_glyph": "雷",
        "effects": [
          {
            "type": "spawn_zone",
            "target": "target_pos",
            "radius": 68.0,
            "duration": 0.85,
            "atk_multiplier": 1.85,
            "on_explode": []
          },
          {
            "type": "restore_resource",
            "target": "self",
            "cost_type": "mp",
            "flat_amount": 20
          }
        ]
      },
      "meta": {
        "delivery": "telegraph_zone",
        "secondary": "restore_resource",
        "tier": "Standard",
        "power_budget": 29.78,
        "school": "dosul",
        "cost": "27 ENERGY",
        "cooldown": 5.32
      },
      "eval": {
        "episodes": 10,
        "wins": 4,
        "losses": 3,
        "draws": 3,
        "win_rate_pct": 55.0,
        "mean_return": 2.28,
        "avg_dist_px": 165.2,
        "avg_steps": 216.5,
        "casts_per_ep": 2.0,
        "fitness": 0.7985,
        "delivery_bin": 2,
        "role_bin": 2
      }
    },
    {
      "spec": {
        "id": "gen_sk_06_dash_stun",
        "name": "[탐색안#06] dash_strike+stun (Light)",
        "school": "martial",
        "kind": "active",
        "passive_trigger": "none",
        "description": "MAP-Elites 자동 생성 후보 (dash_strike + stun, 예산 30.6)",
        "icon_art_id": 602,
        "cost_type": "mp",
        "cost_amount": 24,
        "cooldown": 4.59,
        "unlock_level": 1,
        "cast_glyph": "",
        "effects": [
          {
            "type": "dash_impulse",
            "target": "self",
            "speed": 420.0,
            "duration": 0.25
          },
          {
            "type": "damage_aoe",
            "target": "caster_aoe",
            "radius": 72.0,
            "atk_multiplier": 1.23,
            "knockback": 180.0
          },
          {
            "type": "stun",
            "target": "caster_aoe",
            "radius": 84.0,
            "duration": 0.81
          }
        ]
      },
      "meta": {
        "delivery": "dash_strike",
        "secondary": "stun",
        "tier": "Light",
        "power_budget": 30.64,
        "school": "martial",
        "cost": "24 MP",
        "cooldown": 4.59
      },
      "eval": {
        "episodes": 10,
        "wins": 3,
        "losses": 6,
        "draws": 1,
        "win_rate_pct": 35.0,
        "mean_return": -0.67,
        "avg_dist_px": 149.0,
        "avg_steps": 268.8,
        "casts_per_ep": 6.7,
        "fitness": 0.7852,
        "delivery_bin": 1,
        "role_bin": 1
      }
    },
    {
      "spec": {
        "id": "gen_sk_05_mele_stun",
        "name": "[탐색안#05] melee_aoe+stun (Heavy)",
        "school": "martial",
        "kind": "active",
        "passive_trigger": "none",
        "description": "MAP-Elites 자동 생성 후보 (melee_aoe + stun, 예산 37.5)",
        "icon_art_id": 602,
        "cost_type": "mp",
        "cost_amount": 39,
        "cooldown": 7.79,
        "unlock_level": 1,
        "cast_glyph": "",
        "effects": [
          {
            "type": "vfx",
            "art_id": 602,
            "scale": 3.2,
            "duration": 0.3,
            "tint": [
              255,
              220,
              120,
              230
            ]
          },
          {
            "type": "damage_aoe",
            "target": "caster_aoe",
            "radius": 96.0,
            "atk_multiplier": 2.06,
            "knockback": 210.0
          },
          {
            "type": "stun",
            "target": "caster_aoe",
            "radius": 84.0,
            "duration": 1.19
          }
        ]
      },
      "meta": {
        "delivery": "melee_aoe",
        "secondary": "stun",
        "tier": "Heavy",
        "power_budget": 37.54,
        "school": "martial",
        "cost": "39 MP",
        "cooldown": 7.79
      },
      "eval": {
        "episodes": 10,
        "wins": 2,
        "losses": 5,
        "draws": 3,
        "win_rate_pct": 35.0,
        "mean_return": -3.56,
        "avg_dist_px": 153.2,
        "avg_steps": 232.9,
        "casts_per_ep": 3.8,
        "fitness": 0.7452,
        "delivery_bin": 0,
        "role_bin": 1
      }
    },
    {
      "spec": {
        "id": "gen_sk_25_tele_buff",
        "name": "[탐색안#25] telegraph_zone+buff_speed (Heavy)",
        "school": "dosul",
        "kind": "active",
        "passive_trigger": "none",
        "description": "MAP-Elites 자동 생성 후보 (telegraph_zone + buff_speed, 예산 36.1)",
        "icon_art_id": 603,
        "cost_type": "energy",
        "cost_amount": 37,
        "cooldown": 7.55,
        "unlock_level": 1,
        "cast_glyph": "雷",
        "effects": [
          {
            "type": "spawn_zone",
            "target": "target_pos",
            "radius": 68.0,
            "duration": 0.85,
            "atk_multiplier": 2.31,
            "on_explode": []
          },
          {
            "type": "buff_stat",
            "target": "self",
            "stat": "speed",
            "multiplier": 1.28,
            "duration": 3.5
          }
        ]
      },
      "meta": {
        "delivery": "telegraph_zone",
        "secondary": "buff_speed",
        "tier": "Heavy",
        "power_budget": 36.06,
        "school": "dosul",
        "cost": "37 ENERGY",
        "cooldown": 7.55
      },
      "eval": {
        "episodes": 10,
        "wins": 4,
        "losses": 5,
        "draws": 1,
        "win_rate_pct": 45.0,
        "mean_return": 2.29,
        "avg_dist_px": 164.5,
        "avg_steps": 228.2,
        "casts_per_ep": 1.0,
        "fitness": 0.7212,
        "delivery_bin": 2,
        "role_bin": 1
      }
    },
    {
      "spec": {
        "id": "gen_sk_11_dash_shie",
        "name": "[탐색안#11] dash_strike+shield (Heavy)",
        "school": "dosul",
        "kind": "active",
        "passive_trigger": "none",
        "description": "MAP-Elites 자동 생성 후보 (dash_strike + shield, 예산 38.2)",
        "icon_art_id": 603,
        "cost_type": "energy",
        "cost_amount": 39,
        "cooldown": 7.9,
        "unlock_level": 1,
        "cast_glyph": "疾",
        "effects": [
          {
            "type": "dash_impulse",
            "target": "self",
            "speed": 420.0,
            "duration": 0.25
          },
          {
            "type": "damage_aoe",
            "target": "caster_aoe",
            "radius": 72.0,
            "atk_multiplier": 1.81,
            "knockback": 180.0
          },
          {
            "type": "shield",
            "target": "self",
            "flat_amount": 52,
            "duration": 4.5
          }
        ]
      },
      "meta": {
        "delivery": "dash_strike",
        "secondary": "shield",
        "tier": "Heavy",
        "power_budget": 38.17,
        "school": "dosul",
        "cost": "39 ENERGY",
        "cooldown": 7.9
      },
      "eval": {
        "episodes": 10,
        "wins": 3,
        "losses": 5,
        "draws": 2,
        "win_rate_pct": 40.0,
        "mean_return": 0.17,
        "avg_dist_px": 156.3,
        "avg_steps": 242.9,
        "casts_per_ep": 1.0,
        "fitness": 0.6439,
        "delivery_bin": 1,
        "role_bin": 2
      }
    },
    {
      "spec": {
        "id": "gen_sk_01_dash_none",
        "name": "[탐색안#01] dash_strike+none (Standard)",
        "school": "martial",
        "kind": "active",
        "passive_trigger": "none",
        "description": "MAP-Elites 자동 생성 후보 (dash_strike + none, 예산 24.7)",
        "icon_art_id": 602,
        "cost_type": "mp",
        "cost_amount": 24,
        "cooldown": 4.68,
        "unlock_level": 1,
        "cast_glyph": "",
        "effects": [
          {
            "type": "dash_impulse",
            "target": "self",
            "speed": 420.0,
            "duration": 0.25
          },
          {
            "type": "damage_aoe",
            "target": "caster_aoe",
            "radius": 72.0,
            "atk_multiplier": 1.45,
            "knockback": 180.0
          }
        ]
      },
      "meta": {
        "delivery": "dash_strike",
        "secondary": "none",
        "tier": "Standard",
        "power_budget": 24.68,
        "school": "martial",
        "cost": "24 MP",
        "cooldown": 4.68
      },
      "eval": {
        "episodes": 10,
        "wins": 0,
        "losses": 10,
        "draws": 0,
        "win_rate_pct": 0.0,
        "mean_return": -5.68,
        "avg_dist_px": 144.2,
        "avg_steps": 256.9,
        "casts_per_ep": 6.3,
        "fitness": 0.45,
        "delivery_bin": 1,
        "role_bin": 0
      }
    }
  ]
}
```
<!-- RL_SKILL_DISCOVERY_JSON_END -->

</details>
