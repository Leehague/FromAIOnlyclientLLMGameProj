"""
Core backend for Chronicle of Mount Jangbaek - Game Designer Tool.
Shared by BOTH the Desktop GUI (tools/designer_ui.py) and CLI (tools/designer_tool.py).

Features:
1. Map creation, editing, flood-fill, resize, validation (data/maps/*.txt + data/maps.json)
2. Art resource upload, art_mapping.txt registration, docs/art/art_resources.md sync, verification
3. Art resource requirement tracking (data/art_requests.json) for future LLM image generation
4. Game design JSON document viewer, search (single & global), structured editing, validation
"""
from __future__ import annotations

import base64
import copy
import datetime
import io
import json
import math
import os
import random
import re
import shutil
import urllib.error
import urllib.request
from collections import deque
from pathlib import Path
from typing import Any, Dict, List, Optional, Tuple

from PIL import Image, ImageDraw, ImageFont

# Category -> (id_min, id_max, assets_subdir, default_size)
ART_CATEGORIES: Dict[str, Tuple[int, int, str, str]] = {
    "tiles":      (1,   99,  "assets/tiles",      "32x32"),
    "characters": (101, 199, "assets/characters", "384x768"),
    "monsters":   (201, 299, "assets/monsters",   "160x40"),
    "boss":       (301, 399, "assets/boss",       "320x160"),
    "npcs":       (401, 499, "assets/npcs",       "320x80"),
    "items":      (501, 599, "assets/items",      "32x32"),
    "effects":    (601, 699, "assets/effects",    "128x32"),
    "props":      (701, 799, "assets/props",      "64x80"),
}

# Audio resource categories: category -> (assets_subdir, Korean label)
AUDIO_CATEGORIES: Dict[str, Tuple[str, str]] = {
    "bgm":     ("assets/music/bgm",     "배경음악 (BGM)"),
    "sfx":     ("assets/music/sfx",     "효과음 (SFX)"),
    "ambient": ("assets/music/ambient", "환경음 (Ambient)"),
}

AUDIO_ALLOWED_EXTS: Tuple[str, ...] = (".ogg", ".wav", ".mp3", ".flac")

AUDIO_TARGET_TYPES: Dict[str, str] = {
    "unassigned": "미지정 (적용 대기)",
    "map":        "맵 BGM (특정 맵 지정)",
    "state":      "게임 상태 BGM (로비/마을/필드/보스)",
    "boss":       "보스전 전용 BGM (특정 보스 지정)",
    "combat":     "전투 / 추격 / 경보 테마",
    "cutscene":   "컷신 / 이벤트 테마",
    "ui":         "UI / 시스템 효과음",
}

AUDIO_STATE_TARGETS: List[Tuple[str, str]] = [
    ("title",     "로비 / 타이틀 화면"),
    ("town",      "일반 마을 기본"),
    ("field",     "일반 필드 기본"),
    ("boss",      "일반 보스전 기본"),
    ("stealth",   "잠입 / 통금 경보"),
    ("mindscape", "심상 수련 (거울 자아)"),
    ("victory",   "승리 / 엔딩"),
    ("gameover",  "게임오버"),
]

AUDIO_ROUTING_CONDITIONS: Dict[str, str] = {
    "captain_alerted":   "포두 대장 경보 전파 완료 (생존 중)",
    "guard_chasing":     "포졸 식별 · 추격 / 교전 상태",
    "world_flag":        "월드 플래그 활성 (예: hanyang_curfew_alert)",
    "world_flag_absent": "월드 플래그 비활성",
    "boss_active":       "보스전 진행 중",
    "map_default":       "맵 기본 BGM",
    "screen":            "화면 상태 (title/playing/gameover/victory)",
}

AUDIO_ROUTING_SCREENS: Tuple[str, ...] = ("playing", "title", "gameover", "victory", "any")
AUDIO_CONTRACT_VERSION: str = "1.0"

# Supported mathematical curve types for parametric map tile placement
MAP_CURVE_FUNCTIONS: Dict[str, Dict[str, str]] = {
    "linear": {
        "label": "일차함수 (직선)",
        "formula_x": "y = a · (x - x0) + b",
        "formula_y": "x = a · (y - y0) + b",
    },
    "quadratic": {
        "label": "이차함수 (포물선)",
        "formula_x": "y = a · (x - h)² + k",
        "formula_y": "x = a · (y - h)² + k",
    },
    "sine": {
        "label": "사인함수 (물결/곡선)",
        "formula_x": "y = A · sin(2π(x - x0)/P + φ°) + k",
        "formula_y": "x = A · sin(2π(y - y0)/P + φ°) + k",
    },
    "cosine": {
        "label": "코사인함수 (물결/아치)",
        "formula_x": "y = A · cos(2π(x - x0)/P + φ°) + k",
        "formula_y": "x = A · cos(2π(y - y0)/P + φ°) + k",
    },
    "ellipse": {
        "label": "원 / 타원",
        "formula_x": "((x - cx)/rx)² + ((y - cy)/ry)² = 1",
        "formula_y": "((x - cx)/rx)² + ((y - cy)/ry)² = 1",
    },
}

# Supported Image Generation Model Providers for Pending Art Requirements -> art_staging/
ART_GEN_PROVIDERS: Dict[str, Dict[str, Any]] = {
    "gemini_image": {
        "label": "Google Gemini Image (권장)",
        "default_model": "gemini-2.5-flash-image",
        "env_keys": ["GEMINI_API_KEY", "GOOGLE_API_KEY"],
        "requires_key": True,
        "default_endpoint": "https://generativelanguage.googleapis.com/v1beta/models/{model}:generateContent",
        "description": "Gemini 네이티브 이미지 생성 API (GEMINI_API_KEY 필요)",
    },
    "gemini_imagen": {
        "label": "Google Imagen 3/4",
        "default_model": "imagen-3.0-generate-002",
        "env_keys": ["GEMINI_API_KEY", "GOOGLE_API_KEY"],
        "requires_key": True,
        "default_endpoint": "https://generativelanguage.googleapis.com/v1beta/models/{model}:predict",
        "description": "Google Imagen 전용 REST API (GEMINI_API_KEY 필요)",
    },
    "openai": {
        "label": "OpenAI Images (gpt-image-1 / dall-e-3)",
        "default_model": "gpt-image-1",
        "env_keys": ["OPENAI_API_KEY"],
        "requires_key": True,
        "default_endpoint": "https://api.openai.com/v1/images/generations",
        "description": "OpenAI 이미지 생성 API (OPENAI_API_KEY 필요)",
    },
    "sd_webui": {
        "label": "로컬 Stable Diffusion WebUI (무료/오프라인)",
        "default_model": "sd-local",
        "env_keys": [],
        "requires_key": False,
        "default_endpoint": "http://127.0.0.1:7860/sdapi/v1/txt2img",
        "description": "로컬 Automatic1111 / Forge WebUI API (--api 플래그 실행 시)",
    },
    "dry_run": {
        "label": "오프라인 시뮬레이터 (dry_run · API 미사용)",
        "default_model": "local-placeholder",
        "env_keys": [],
        "requires_key": False,
        "default_endpoint": "",
        "description": "API 키 없이 시안 생성→스테이징→미리보기 시트 파이프라인 검증용",
    },
}

ART_GEN_VARIANT_STYLES: List[Tuple[str, str]] = [
    ("정통 조선 고증 · 선명한 실루엣", "Classic authentic Joseon dynasty historical palette, clean crisp dark pixel outline, well-balanced proportions."),
    ("중후한 HD-2D 음영 · 디테일 강조", "Rich atmospheric HD-2D shading with strong contrast, intricate traditional Korean textile/armor/woodwork details."),
    ("선명한 포인트 색감 · 개성 변주", "Vibrant traditional Obangsaek accent highlights, dynamic heroic silhouette and expressive visual focal details."),
]

# Supported Design JSON documents: doc_key -> metadata
# mode: "list" (root[collection_key] is list of objects with id_field),
#       "object" (root is a single spec object like player.json),
#       "kv" (root[collection_key] is dict of key -> string like strings.json)
DESIGN_DOCS: Dict[str, Dict[str, Any]] = {
    "items":    {"file": "data/items.json",    "label": "아이템 (items.json)",      "mode": "list",   "collection": "items",    "id_field": "id",  "name_field": "name"},
    "monsters": {"file": "data/monsters.json", "label": "필드 몬스터 (monsters.json)", "mode": "list", "collection": "monsters", "id_field": "id",  "name_field": "name"},
    "bosses":   {"file": "data/bosses.json",   "label": "보스 몬스터 (bosses.json)",   "mode": "list", "collection": "bosses",   "id_field": "id",  "name_field": "name"},
    "npcs":     {"file": "data/npcs.json",     "label": "NPC (npcs.json)",          "mode": "list",   "collection": "npcs",     "id_field": "id",  "name_field": "name"},
    "quests":   {"file": "data/quests.json",   "label": "퀘스트 (quests.json)",      "mode": "list",   "collection": "quests",   "id_field": "id",  "name_field": "title"},
    "maps":     {"file": "data/maps.json",     "label": "맵 메타데이터 (maps.json)", "mode": "list",   "collection": "maps",     "id_field": "id",  "name_field": "name"},
    "tiles":    {"file": "data/tiles.json",    "label": "타일 정의 (tiles.json)",    "mode": "list",   "collection": "tiles",    "id_field": "id",  "name_field": "name"},
    "player":   {"file": "data/player.json",   "label": "플레이어 스펙 (player.json)","mode": "object", "collection": None,       "id_field": None,  "name_field": "name"},
    "strings":  {"file": "data/strings.json",  "label": "UI 문자열 (strings.json)",  "mode": "kv",     "collection": "strings",  "id_field": None,  "name_field": None},
    "skills":   {"file": "data/skills.json",   "label": "스킬 조합 스펙 (skills.json)", "mode": "list", "collection": "skills",   "id_field": "id",  "name_field": "name"},
    "keybindings": {"file": "data/keybindings.json", "label": "기본 조작키 (keybindings.json)", "mode": "list", "collection": "bindings", "id_field": "action", "name_field": "action"},
    "audio":    {"file": "data/audio.json",    "label": "오디오·BGM 리소스 (audio.json)", "mode": "list", "collection": "tracks",   "id_field": "id",  "name_field": "korean_name"},
    "dosul_chants": {"file": "data/dosul_chants.json", "label": "도술 진언·한자 테이블 (dosul_chants.json)", "mode": "list", "collection": "chants", "id_field": "id", "name_field": "name"},
}

SKILL_COST_TYPES: Tuple[str, ...] = ("mp", "energy", "hp", "cast", "none")
SKILL_SCHOOLS: Tuple[str, ...] = ("martial", "dosul")
SKILL_KINDS: Tuple[str, ...] = ("active", "passive", "gyeonggong")
PASSIVE_TRIGGERS: Tuple[str, ...] = ("none", "always", "on_hit", "on_crit", "on_kill", "on_damaged", "on_low_hp")

# Role-based documentation directories under docs/
# Each role (designer / art / code) is strictly scoped to its own docs/<role>/ folder.
DOC_ROLE_DIRS: Dict[str, str] = {
    "designer": "designer",
    "art":      "art",
    "code":     "code",
}
DOC_ROLE_ALIASES: Dict[str, str] = {
    "designer": "designer",
    "art":      "art",
    "code":     "code",
    "coder":    "code",
}

SKILL_TARGETS: Tuple[str, ...] = (
    "self",
    "caster_aoe",
    "front_cone",
    "aim_point",
    "hit_target",
    "hit_point",
)

# Atomic Effect Handler Registry catalog (mirrors C++ SkillManager::RegisterBuiltinEffects)
SKILL_EFFECT_CATALOG: Dict[str, Dict[str, Any]] = {
    "damage_aoe": {
        "label": "범위 피해 (damage_aoe)",
        "color": "#d9534f",
        "description": "지정 반경 또는 전방 부채꼴 범위 내 적에게 공격력 비례 피해를 주고 넉백합니다.",
        "child_branch": None,
        "defaults": {"type": "damage_aoe", "target": "caster_aoe", "radius": 72.0, "atk_multiplier": 1.5, "knockback": 200.0},
        "fields": [
            ("target", "타겟 (caster_aoe/front_cone)", "target"),
            ("radius", "반경 (px)", "float"),
            ("cone_angle_deg", "부채꼴 각도 (front_cone)", "float"),
            ("atk_multiplier", "공격력 계수", "float"),
            ("flat_amount", "고정 추가 피해", "int"),
            ("knockback", "넉백 강도", "float"),
        ],
    },
    "damage_target": {
        "label": "단일 피해 (damage_target)",
        "color": "#e06c53",
        "description": "on_hit 적중 대상에게 단일 피해를 가합니다.",
        "child_branch": None,
        "defaults": {"type": "damage_target", "target": "hit_target", "atk_multiplier": 1.2, "knockback": 150.0},
        "fields": [
            ("target", "타겟", "target"),
            ("atk_multiplier", "공격력 계수", "float"),
            ("flat_amount", "고정 추가 피해", "int"),
            ("knockback", "넉백 강도", "float"),
        ],
    },
    "stun": {
        "label": "기절 / 스턴 (stun)",
        "color": "#e6b83a",
        "description": "적중 대상 또는 범위 내 적을 일정 시간 행동 불가(기절) 상태로 만듭니다.",
        "child_branch": None,
        "defaults": {"type": "stun", "target": "caster_aoe", "radius": 72.0, "duration": 1.5},
        "fields": [
            ("target", "타겟 (hit_target/caster_aoe/front_cone)", "target"),
            ("radius", "범위 반경 (px)", "float"),
            ("cone_angle_deg", "부채꼴 각도", "float"),
            ("duration", "기절 지속시간 (초)", "float"),
        ],
    },
    "heal": {
        "label": "체력 회복 (heal)",
        "color": "#4cae6e",
        "description": "시전자의 HP를 고정 수치 + 최대 HP 비율만큼 회복합니다.",
        "child_branch": None,
        "defaults": {"type": "heal", "target": "self", "flat_amount": 30, "max_hp_ratio": 0.15},
        "fields": [
            ("target", "타겟", "target"),
            ("flat_amount", "고정 회복량", "int"),
            ("max_hp_ratio", "최대HP 비례 (0.0~1.0)", "float"),
        ],
    },
    "shield": {
        "label": "보호막 생성 (shield)",
        "color": "#4da6e8",
        "description": "피해를 우선 흡수하는 보호막을 일정 시간 부여합니다.",
        "child_branch": None,
        "defaults": {"type": "shield", "target": "self", "flat_amount": 50, "duration": 6.0},
        "fields": [
            ("target", "타겟", "target"),
            ("flat_amount", "보호막 흡수량", "int"),
            ("max_hp_ratio", "최대HP 비례 추가", "float"),
            ("duration", "지속시간 (초)", "float"),
        ],
    },
    "buff_stat": {
        "label": "능력치 버프 (buff_stat)",
        "color": "#a86ce0",
        "description": "일정 시간 공격력 배율 및 이동속도 배율을 증가시킵니다.",
        "child_branch": None,
        "defaults": {"type": "buff_stat", "target": "self", "atk_buff_mult": 1.3, "speed_buff_mult": 1.2, "duration": 6.0},
        "fields": [
            ("target", "타겟", "target"),
            ("atk_buff_mult", "공격력 배율 (예: 1.35)", "float"),
            ("speed_buff_mult", "이속 배율 (예: 1.25)", "float"),
            ("duration", "지속시간 (초)", "float"),
        ],
    },
    "dash_impulse": {
        "label": "돌진 이동 (dash_impulse)",
        "color": "#3cb8b8",
        "description": "바라보는 방향으로 고속 돌진합니다 (무적 부여 가능).",
        "child_branch": None,
        "defaults": {"type": "dash_impulse", "target": "self", "speed": 430.0, "duration": 0.22, "grant_invuln": True},
        "fields": [
            ("target", "타겟", "target"),
            ("speed", "돌진 속도", "float"),
            ("duration", "돌진 시간 (초)", "float"),
            ("grant_invuln", "돌진 중 무적", "bool"),
        ],
    },
    "spawn_projectile": {
        "label": "투사체 생성 (spawn_projectile)",
        "color": "#e88835",
        "description": "전방으로 투사체를 발사하며 적중 시 하위 on_hit 파이프라인을 실행합니다.",
        "child_branch": "on_hit",
        "defaults": {"type": "spawn_projectile", "count": 1, "spread_deg": 18.0, "speed": 270.0, "art_id": 603, "atk_multiplier": 1.2, "on_hit": []},
        "fields": [
            ("count", "투사체 개수", "int"),
            ("spread_deg", "확산 각도 (도)", "float"),
            ("speed", "투사체 속도", "float"),
            ("art_id", "스프라이트 Art ID", "int"),
            ("atk_multiplier", "적중 공격력 계수", "float"),
            ("flat_amount", "고정 추가 피해", "int"),
        ],
    },
    "spawn_zone": {
        "label": "예고 장판 생성 (spawn_zone)",
        "color": "#5878e0",
        "description": "지정 지점에 예고 장판을 생성하고 폭발 시 하위 on_explode 파이프라인을 실행합니다.",
        "child_branch": "on_explode",
        "defaults": {"type": "spawn_zone", "target": "aim_point", "distance": 72.0, "radius": 58.0, "telegraph_sec": 0.65, "on_explode": []},
        "fields": [
            ("target", "설치 위치 (aim_point/hit_point/self)", "target"),
            ("distance", "전방 거리 (aim_point)", "float"),
            ("radius", "장판 반경 (px)", "float"),
            ("telegraph_sec", "예고 후 폭발 시간 (초)", "float"),
            ("atk_multiplier", "기본 피해 계수(하위 미사용시)", "float"),
            ("flat_amount", "기본 고정 피해", "int"),
        ],
    },
    "vfx": {
        "label": "시각 이펙트 (vfx)",
        "color": "#7b879e",
        "description": "지정 Art ID의 이펙트 스프라이트를 재생합니다.",
        "child_branch": None,
        "defaults": {"type": "vfx", "art_id": 602, "scale": 2.4, "duration": 0.32, "tint": [255, 225, 140, 235]},
        "fields": [
            ("art_id", "이펙트 Art ID (601~604)", "int"),
            ("scale", "크기 배율", "float"),
            ("duration", "재생 시간 (초)", "float"),
            ("tint", "색상 틴트 RGBA", "rgba"),
        ],
    },
    "restore_resource": {
        "label": "자원 회복 (restore_resource)",
        "color": "#45b884",
        "description": "시전자의 MP, 기력(energy), 또는 HP를 회복합니다.",
        "child_branch": None,
        "defaults": {"type": "restore_resource", "target": "self", "resource_type": "mp", "flat_amount": 30},
        "fields": [
            ("target", "타겟", "target"),
            ("resource_type", "자원 종류 (mp/energy/hp)", "resource"),
            ("flat_amount", "회복량", "int"),
        ],
    },
    "disguise": {
        "label": "둔갑 변신 (disguise)",
        "color": "#52c4a8",
        "description": "주변 사물·인물·몬스터로 둔갑하며 대상 이동속도(고정 사물은 느린 지정 속도)를 계승합니다.",
        "child_branch": None,
        "defaults": {"type": "disguise", "target": "self", "duration": 18.0, "radius": 240.0, "speed": 62.0},
        "fields": [
            ("target", "타겟", "target"),
            ("duration", "둔갑 지속시간 (초)", "float"),
            ("radius", "주변 대상 탐색 반경 (px)", "float"),
            ("speed", "고정 사물/NPC 기본 이동속도 (px/s)", "float"),
        ],
    },
    "thunder_rite_strike": {
        "label": "신성 천뢰 강림 (thunder_rite_strike)",
        "color": "#60c8ff",
        "description": "조준 반경 내 모든 적에게 전류를 연결해 피해를 균등 분배(단일 극대화)하고, 선업 비례 추가 피해 및 성취 단계별 1→2→4줄기·극성 전류 보호막을 발동합니다.",
        "child_branch": None,
        "defaults": {
            "type": "thunder_rite_strike",
            "target": "aim_point",
            "distance": 96.0,
            "radius": 72.0,
            "atk_multiplier": 2.6,
            "knockback": 220.0,
            "stun_duration": 2.0,
            "split_damage_by_targets": True,
            "min_split_ratio": 0.25,
            "good_karma_scale_per_point": 0.008,
            "good_karma_max_bonus": 0.60,
            "bolt_pillar_art_id": 607,
            "impact_ring_art_id": 608,
            "shield_aura_art_id": 609,
            "geukseong_shield_hp": 90,
            "geukseong_buff_duration": 6.5,
            "geukseong_atk_mult": 1.25,
            "geukseong_speed_mult": 1.15,
            "branch_offset": 52.0,
            "screen_flash_sec": 0.11,
        },
        "fields": [
            ("distance", "전방 조준 거리 (px)", "float"),
            ("radius", "낙뢰 감전 반경 (px)", "float"),
            ("atk_multiplier", "총 천뢰 공격력 계수", "float"),
            ("stun_duration", "감전 기절 시간 (초)", "float"),
            ("split_damage_by_targets", "범위 적 수로 피해 분배", "bool"),
            ("good_karma_scale_per_point", "선업 1당 추가 피해 비율", "float"),
            ("good_karma_max_bonus", "선업 추가 피해 상한", "float"),
            ("geukseong_shield_hp", "극성 전류 보호막 흡수량", "int"),
            ("geukseong_buff_duration", "극성 보호막·버프 지속(초)", "float"),
        ],
    },
}


def now_iso() -> str:
    return datetime.datetime.now().strftime("%Y-%m-%d %H:%M:%S")


class DesignerCore:
    def __init__(self, project_root: Optional[str | Path] = None):
        if project_root is None:
            self.root = Path(__file__).resolve().parent.parent
        else:
            self.root = Path(project_root).resolve()

        self.data_dir = self.root / "data"
        self.maps_dir = self.data_dir / "maps"
        self.docs_dir = self.root / "docs"
        self.assets_dir = self.root / "assets"
        self.staging_dir = self.root / "art_staging"
        self.art_mapping_path = self.data_dir / "art_mapping.txt"
        self.art_requests_path = self.data_dir / "art_requests.json"
        self.ui_layout_path = self.data_dir / "ui_layout.json"
        self.skills_path = self.data_dir / "skills.json"
        self.weapon_sockets_path = self.data_dir / "weapon_sockets.json"
        self.audio_path = self.data_dir / "audio.json"
        self.audio_requests_path = self.data_dir / "audio_requests.json"
        self.audio_bridge_path = self.root / ".audio_bridge.json"
        self.audio_inbox_dir = self.root / "audio_inbox"
        self.music_dir = self.assets_dir / "music"
        self.art_doc_path = self.docs_dir / "art" / "art_resources.md"

    # ------------------------------------------------------------------
    # Low-level JSON I/O
    # ------------------------------------------------------------------
    def _read_json(self, rel_path: str | Path) -> Any:
        p = self.root / rel_path if not Path(rel_path).is_absolute() else Path(rel_path)
        with open(p, "r", encoding="utf-8") as f:
            return json.load(f)

    def _write_json(self, rel_path: str | Path, data: Any) -> None:
        p = self.root / rel_path if not Path(rel_path).is_absolute() else Path(rel_path)
        p.parent.mkdir(parents=True, exist_ok=True)
        with open(p, "w", encoding="utf-8", newline="\n") as f:
            json.dump(data, f, ensure_ascii=False, indent=2)
            f.write("\n")

    # ==================================================================
    # 1. MAP CREATION & EDITING (data/maps/*.txt + data/maps.json)
    # ==================================================================
    def list_tiles(self) -> List[Dict[str, Any]]:
        data = self._read_json("data/tiles.json")
        return list(data.get("tiles", []))

    def get_tile_map(self) -> Dict[int, Dict[str, Any]]:
        return {int(t["id"]): t for t in self.list_tiles()}

    def list_maps(self) -> List[Dict[str, Any]]:
        maps_json = self._read_json("data/maps.json")
        result = []
        for m in maps_json.get("maps", []):
            txt_path = self.root / m["txt_path"]
            w, h = 0, 0
            if txt_path.exists():
                grid, _ = self._parse_map_txt(txt_path)
                h = len(grid)
                w = len(grid[0]) if h > 0 else 0
            entry = dict(m)
            entry["width"] = w
            entry["height"] = h
            entry["txt_exists"] = txt_path.exists()
            result.append(entry)
        return result

    def _parse_map_txt(self, path: Path) -> Tuple[List[List[int]], List[str]]:
        comments: List[str] = []
        grid: List[List[int]] = []
        with open(path, "r", encoding="utf-8") as f:
            for raw in f:
                s = raw.strip()
                if not s:
                    continue
                if s.startswith("#"):
                    comments.append(s)
                    continue
                row = [int(tok) for tok in s.split()]
                if row:
                    grid.append(row)
        return grid, comments

    def load_map(self, map_id: str) -> Dict[str, Any]:
        maps_json = self._read_json("data/maps.json")
        meta = next((m for m in maps_json.get("maps", []) if m["id"] == map_id), None)
        if meta is None:
            raise ValueError(f"Map ID not found in data/maps.json: {map_id}")
        txt_path = self.root / meta["txt_path"]
        if not txt_path.exists():
            raise FileNotFoundError(f"Map txt file not found: {txt_path}")
        grid, comments = self._parse_map_txt(txt_path)
        h = len(grid)
        w = len(grid[0]) if h > 0 else 0
        return {
            "meta": meta,
            "width": w,
            "height": h,
            "grid": grid,
            "comments": comments,
        }

    def save_map_grid(
        self,
        map_id: str,
        grid: List[List[int]],
        comments: Optional[List[str]] = None,
    ) -> Dict[str, Any]:
        if not grid or not grid[0]:
            raise ValueError("Grid cannot be empty")
        w = len(grid[0])
        for row in grid:
            if len(row) != w:
                raise ValueError("All rows in tile grid must have the same width")
        valid_tiles = set(self.get_tile_map().keys())
        for y, row in enumerate(grid):
            for x, tid in enumerate(row):
                if tid not in valid_tiles:
                    raise ValueError(f"Invalid tile ID {tid} at ({x}, {y})")

        maps_json = self._read_json("data/maps.json")
        meta = next((m for m in maps_json.get("maps", []) if m["id"] == map_id), None)
        if meta is None:
            raise ValueError(f"Map ID not found in data/maps.json: {map_id}")

        txt_path = self.root / meta["txt_path"]
        txt_path.parent.mkdir(parents=True, exist_ok=True)
        h = len(grid)

        header_lines = comments if comments else [
            f"# Map: {map_id} ({meta.get('name', map_id)}) | Size: {w} x {h}",
            "# Generated/Edited by Designer Tool",
        ]
        # Keep size header up to date if standard header format is present
        if header_lines and header_lines[0].startswith(f"# Map: {map_id}"):
            header_lines = list(header_lines)
            header_lines[0] = f"# Map: {map_id} ({meta.get('name', map_id)}) | Size: {w} x {h}"

        with open(txt_path, "w", encoding="utf-8", newline="\n") as f:
            for c in header_lines:
                f.write(c.rstrip() + "\n")
            for row in grid:
                f.write(" ".join(f"{int(tid):02d}" for tid in row) + "\n")

        return {"map_id": map_id, "txt_path": meta["txt_path"], "width": w, "height": h}

    def create_map(
        self,
        map_id: str,
        name: str,
        map_type: str = "field",
        width: int = 24,
        height: int = 18,
        fill_tile: int = 0,
        border_tile: int = 6,
        safe_zone: Optional[bool] = None,
    ) -> Dict[str, Any]:
        if not re.match(r"^[a-z0-9_]+$", map_id):
            raise ValueError("map_id must contain only lowercase letters, digits, and underscores")
        if width < 4 or height < 4 or width > 512 or height > 512:
            raise ValueError("width and height must be between 4 and 512")
        if map_type not in ("town", "field", "boss"):
            raise ValueError("map_type must be one of: town, field, boss")

        valid_tiles = self.get_tile_map()
        if fill_tile not in valid_tiles or border_tile not in valid_tiles:
            raise ValueError("fill_tile and border_tile must be valid tile IDs from data/tiles.json")

        maps_json = self._read_json("data/maps.json")
        if any(m["id"] == map_id for m in maps_json.get("maps", [])):
            raise ValueError(f"Map ID already exists: {map_id}")

        if safe_zone is None:
            safe_zone = (map_type == "town")

        tint = [255, 250, 240] if map_type == "town" else ([245, 225, 225] if map_type == "boss" else [235, 240, 235])
        rel_txt = f"data/maps/{map_id}.txt"
        new_meta = {
            "id": map_id,
            "name": name,
            "type": map_type,
            "txt_path": rel_txt,
            "safe_zone": bool(safe_zone),
            "ambient_tint": tint,
            "regions": [],
            "warps": [],
            "monster_spawns": [],
            "boss_spawn": None,
        }
        maps_json.setdefault("maps", []).append(new_meta)
        self._write_json("data/maps.json", maps_json)

        grid = []
        for y in range(height):
            row = []
            for x in range(width):
                if x == 0 or y == 0 or x == width - 1 or y == height - 1:
                    row.append(border_tile)
                else:
                    row.append(fill_tile)
            grid.append(row)

        self.save_map_grid(map_id, grid)
        return {"meta": new_meta, "width": width, "height": height}

    def delete_map(self, map_id: str, remove_txt: bool = True) -> Dict[str, Any]:
        maps_json = self._read_json("data/maps.json")
        maps_list = maps_json.get("maps", [])
        target = next((m for m in maps_list if m["id"] == map_id), None)
        if target is None:
            raise ValueError(f"Map ID not found: {map_id}")
        maps_json["maps"] = [m for m in maps_list if m["id"] != map_id]
        self._write_json("data/maps.json", maps_json)
        txt_path = self.root / target["txt_path"]
        if remove_txt and txt_path.exists():
            txt_path.unlink()
        return {"deleted": map_id, "removed_txt": remove_txt}

    def set_map_tile(self, map_id: str, x: int, y: int, tile_id: int) -> Dict[str, Any]:
        m = self.load_map(map_id)
        grid = m["grid"]
        if not (0 <= y < m["height"] and 0 <= x < m["width"]):
            raise IndexError(f"Coordinate ({x}, {y}) out of bounds ({m['width']}x{m['height']})")
        old_tile = grid[y][x]
        grid[y][x] = tile_id
        self.save_map_grid(map_id, grid, m["comments"])
        return {"map_id": map_id, "x": x, "y": y, "old_tile": old_tile, "new_tile": tile_id}

    def fill_map_rect(
        self, map_id: str, x0: int, y0: int, x1: int, y1: int, tile_id: int
    ) -> Dict[str, Any]:
        m = self.load_map(map_id)
        grid = m["grid"]
        xa, xb = min(x0, x1), max(x0, x1)
        ya, yb = min(y0, y1), max(y0, y1)
        if xa < 0 or ya < 0 or xb >= m["width"] or yb >= m["height"]:
            raise IndexError(f"Rect ({xa},{ya})-({xb},{yb}) out of bounds ({m['width']}x{m['height']})")
        count = 0
        for y in range(ya, yb + 1):
            for x in range(xa, xb + 1):
                grid[y][x] = tile_id
                count += 1
        self.save_map_grid(map_id, grid, m["comments"])
        return {"map_id": map_id, "filled_count": count, "tile_id": tile_id}

    @staticmethod
    def flood_fill_grid(grid: List[List[int]], start_x: int, start_y: int, new_tile: int) -> int:
        h = len(grid)
        w = len(grid[0]) if h else 0
        if not (0 <= start_y < h and 0 <= start_x < w):
            return 0
        target = grid[start_y][start_x]
        if target == new_tile:
            return 0
        q = deque([(start_x, start_y)])
        grid[start_y][start_x] = new_tile
        changed = 1
        while q:
            cx, cy = q.popleft()
            for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                nx, ny = cx + dx, cy + dy
                if 0 <= nx < w and 0 <= ny < h and grid[ny][nx] == target:
                    grid[ny][nx] = new_tile
                    q.append((nx, ny))
                    changed += 1
        return changed

    # ------------------------------------------------------------------
    # Geometric, Parametric Curve, Scatter & Batch Map Tile Placement
    # ------------------------------------------------------------------
    @staticmethod
    def _bresenham_raw(x0: int, y0: int, x1: int, y1: int) -> List[Tuple[int, int]]:
        """Classic integer Bresenham line between (x0, y0) and (x1, y1)."""
        pts: List[Tuple[int, int]] = []
        dx = abs(x1 - x0)
        dy = -abs(y1 - y0)
        sx = 1 if x0 < x1 else -1
        sy = 1 if y0 < y1 else -1
        err = dx + dy
        cx, cy = x0, y0
        while True:
            pts.append((cx, cy))
            if cx == x1 and cy == y1:
                break
            e2 = 2 * err
            if e2 >= dy:
                err += dy
                cx += sx
            if e2 <= dx:
                err += dx
                cy += sy
        return pts

    @staticmethod
    def _stamp_points(
        points: List[Tuple[int, int]],
        width: int,
        height: int,
        thickness: int = 1,
        shape: str = "auto",
    ) -> List[Tuple[int, int]]:
        """Expand integer points with a brush footprint of diameter `thickness` and clip to map bounds."""
        t = max(1, int(thickness))
        if width <= 0 or height <= 0:
            return []
        if t == 1:
            result_set = {(x, y) for (x, y) in points if 0 <= x < width and 0 <= y < height}
            return sorted(result_set, key=lambda p: (p[1], p[0]))

        lo = -(t // 2)
        hi = lo + t - 1
        use_circle = (shape == "circle") or (shape == "auto" and t >= 4)
        center_offset = (lo + hi) * 0.5
        radius_sq = (t * 0.5) ** 2 + 0.05

        offsets: List[Tuple[int, int]] = []
        for dy in range(lo, hi + 1):
            for dx in range(lo, hi + 1):
                if use_circle:
                    dist_sq = (dx - center_offset) ** 2 + (dy - center_offset) ** 2
                    if dist_sq > radius_sq:
                        continue
                offsets.append((dx, dy))

        result_set = set()
        for px, py in points:
            for dx, dy in offsets:
                nx, ny = px + dx, py + dy
                if 0 <= nx < width and 0 <= ny < height:
                    result_set.add((nx, ny))
        return sorted(result_set, key=lambda p: (p[1], p[0]))

    @staticmethod
    def compute_symmetry_points(
        points: List[Tuple[int, int]],
        width: int,
        height: int,
        symmetry: str = "none",
    ) -> List[Tuple[int, int]]:
        """Mirror tile coordinates across horizontal/vertical map axes ('none', 'x', 'y', 'xy')."""
        sym = (symmetry or "none").lower().strip()
        if sym == "none" or width <= 0 or height <= 0:
            return sorted(
                {(x, y) for (x, y) in points if 0 <= x < width and 0 <= y < height},
                key=lambda p: (p[1], p[0]),
            )
        out = set()
        for x, y in points:
            candidates = [(x, y)]
            if sym in ("x", "xy"):
                candidates.append((width - 1 - x, y))
            if sym in ("y", "xy"):
                candidates.append((x, height - 1 - y))
            if sym == "xy":
                candidates.append((width - 1 - x, height - 1 - y))
            for cx, cy in candidates:
                if 0 <= cx < width and 0 <= cy < height:
                    out.add((cx, cy))
        return sorted(out, key=lambda p: (p[1], p[0]))

    @staticmethod
    def compute_rect_tiles(
        width: int,
        height: int,
        x: int,
        y: int,
        w: int,
        h: int,
        anchor: str = "top_left",
        outline: bool = False,
        thickness: int = 1,
    ) -> List[Tuple[int, int]]:
        """Compute rectangle tile coordinates using top_left (x,y,w,h) or center (cx,cy,w,h)."""
        if w < 1 or h < 1:
            raise ValueError("Rectangle width (w) and height (h) must be >= 1")
        t = max(1, int(thickness))
        anc = (anchor or "top_left").lower().replace("-", "_").strip()
        if anc == "top_left":
            x0, y0 = int(x), int(y)
        elif anc == "center":
            x0 = int(x) - (int(w) // 2)
            y0 = int(y) - (int(h) // 2)
        else:
            raise ValueError(f"Unsupported anchor mode '{anchor}'. Use 'top_left' or 'center'.")

        x1 = x0 + int(w) - 1
        y1 = y0 + int(h) - 1

        pts: List[Tuple[int, int]] = []
        ry0 = max(0, y0)
        ry1 = min(height - 1, y1)
        rx0 = max(0, x0)
        rx1 = min(width - 1, x1)
        for ty in range(ry0, ry1 + 1):
            for tx in range(rx0, rx1 + 1):
                if outline:
                    on_edge = (
                        (tx - x0) < t
                        or (x1 - tx) < t
                        or (ty - y0) < t
                        or (y1 - ty) < t
                    )
                    if not on_edge:
                        continue
                pts.append((tx, ty))
        return pts

    @staticmethod
    def compute_line_tiles(
        width: int,
        height: int,
        x0: int,
        y0: int,
        x1: int,
        y1: int,
        thickness: int = 1,
    ) -> List[Tuple[int, int]]:
        """Compute line tile coordinates from (x0, y0) to (x1, y1) with optional brush thickness."""
        raw = DesignerCore._bresenham_raw(int(x0), int(y0), int(x1), int(y1))
        return DesignerCore._stamp_points(raw, width, height, thickness=thickness)

    @staticmethod
    def compute_ellipse_tiles(
        width: int,
        height: int,
        cx: float,
        cy: float,
        rx: float,
        ry: float,
        filled: bool = False,
        thickness: int = 1,
    ) -> List[Tuple[int, int]]:
        """Compute circle/ellipse tile coordinates (filled or hollow outline)."""
        rx_f = abs(float(rx))
        ry_f = abs(float(ry))
        if rx_f <= 0.0 and ry_f <= 0.0:
            return DesignerCore._stamp_points([(int(round(cx)), int(round(cy)))], width, height, thickness=thickness)

        if filled:
            eff_rx = max(rx_f, 0.5)
            eff_ry = max(ry_f, 0.5)
            min_x = max(0, int(math.floor(cx - eff_rx)))
            max_x = min(width - 1, int(math.ceil(cx + eff_rx)))
            min_y = max(0, int(math.floor(cy - eff_ry)))
            max_y = min(height - 1, int(math.ceil(cy + eff_ry)))
            pts: List[Tuple[int, int]] = []
            for ty in range(min_y, max_y + 1):
                for tx in range(min_x, max_x + 1):
                    val = ((tx - cx) / eff_rx) ** 2 + ((ty - cy) / eff_ry) ** 2
                    if val <= 1.0 + 1e-6:
                        pts.append((tx, ty))
            return pts

        steps = max(72, int(2.0 * math.pi * max(rx_f, ry_f, 1.0) * 4.0))
        raw_pts: List[Tuple[int, int]] = []
        prev: Optional[Tuple[int, int]] = None
        for i in range(steps + 1):
            theta = (2.0 * math.pi * i) / steps
            px = int(round(cx + rx_f * math.cos(theta)))
            py = int(round(cy + ry_f * math.sin(theta)))
            cur = (px, py)
            if prev is None:
                raw_pts.append(cur)
            elif cur != prev:
                raw_pts.extend(DesignerCore._bresenham_raw(prev[0], prev[1], cur[0], cur[1]))
            prev = cur
        return DesignerCore._stamp_points(raw_pts, width, height, thickness=thickness)

    @staticmethod
    def compute_curve_tiles(
        width: int,
        height: int,
        func_type: str,
        params: Dict[str, Any],
        thickness: int = 1,
    ) -> List[Tuple[int, int]]:
        """
        Compute tile coordinates along a mathematical curve.

        Supported `func_type`:
          - 'linear':    y = a * (x - x0) + b        (or x = a * (y - y0) + b when axis='y')
          - 'quadratic': y = a * (x - h)^2 + k       (vertex form)
          - 'sine':      y = amp * sin(2*pi*(x - x0)/period + rad(phase)) + k
          - 'cosine':    y = amp * cos(2*pi*(x - x0)/period + rad(phase)) + k
          - 'ellipse':   center (cx, cy), radii (rx, ry), filled=bool

        Optional `params`:
          - axis: 'x' (default, y=f(x)) or 'y' (x=f(y))
          - start, end: domain range along axis (defaults to full map span)
          - fill_side: 'none' (default), 'above' (y <= f(x) or x <= f(y)), 'below' (y >= f(x) or x >= f(y))
        """
        ft = (func_type or "").lower().strip()
        if ft not in MAP_CURVE_FUNCTIONS:
            raise ValueError(f"Unsupported curve function '{func_type}'. Choose from: {', '.join(MAP_CURVE_FUNCTIONS)}")

        if ft == "ellipse":
            cx = float(params.get("cx", width * 0.5))
            cy = float(params.get("cy", height * 0.5))
            rx = float(params.get("rx", 5.0))
            ry = float(params.get("ry", 5.0))
            filled = bool(params.get("filled", False))
            return DesignerCore.compute_ellipse_tiles(width, height, cx, cy, rx, ry, filled=filled, thickness=thickness)

        axis = str(params.get("axis", "x")).lower().strip()
        if axis not in ("x", "y"):
            raise ValueError("axis must be 'x' or 'y'")
        fill_side = str(params.get("fill_side", "none")).lower().strip()
        if fill_side not in ("none", "above", "below"):
            raise ValueError("fill_side must be 'none', 'above', or 'below'")

        max_domain = (width - 1) if axis == "x" else (height - 1)
        t_start = float(params.get("start", 0))
        t_end = float(params.get("end", max_domain))
        if t_start > t_end:
            t_start, t_end = t_end, t_start

        def eval_fn(t: float) -> float:
            if ft == "linear":
                a = float(params.get("a", 0.0))
                x0 = float(params.get("x0", t_start))
                b = float(params.get("b", height * 0.5 if axis == "x" else width * 0.5))
                return a * (t - x0) + b
            if ft == "quadratic":
                a = float(params.get("a", 0.05))
                h = float(params.get("h", (t_start + t_end) * 0.5))
                k = float(params.get("k", height * 0.5 if axis == "x" else width * 0.5))
                return a * ((t - h) ** 2) + k
            # sine or cosine
            amp = float(params.get("amp", 4.0))
            period = float(params.get("period", 16.0))
            if abs(period) < 1e-6:
                raise ValueError("period must be non-zero")
            x0 = float(params.get("x0", t_start))
            phase_deg = float(params.get("phase", 0.0))
            k = float(params.get("k", height * 0.5 if axis == "x" else width * 0.5))
            angle = (2.0 * math.pi * (t - x0) / period) + math.radians(phase_deg)
            trig = math.sin(angle) if ft == "sine" else math.cos(angle)
            return amp * trig + k

        # Fill-side mode fills all tiles on one side of the curve within [t_start, t_end]
        if fill_side in ("above", "below"):
            out_set = set()
            i_start = max(0, int(math.floor(t_start)))
            i_end = min(max_domain, int(math.ceil(t_end)))
            if axis == "x":
                for tx in range(i_start, i_end + 1):
                    fy = eval_fn(float(tx))
                    for ty in range(height):
                        if (fill_side == "above" and ty <= fy + 1e-6) or (fill_side == "below" and ty >= fy - 1e-6):
                            out_set.add((tx, ty))
            else:
                for ty in range(i_start, i_end + 1):
                    fx = eval_fn(float(ty))
                    for tx in range(width):
                        if (fill_side == "above" and tx <= fx + 1e-6) or (fill_side == "below" and tx >= fx - 1e-6):
                            out_set.add((tx, ty))
            return sorted(out_set, key=lambda p: (p[1], p[0]))

        # Sub-tile continuous sampling + Bresenham bridging prevents gaps on steep slopes
        span = max(0.0, t_end - t_start)
        steps = max(1, int(math.ceil(span * 4.0)))
        raw_pts: List[Tuple[int, int]] = []
        prev: Optional[Tuple[int, int]] = None
        for i in range(steps + 1):
            t = t_start + (span * i / steps) if steps > 0 else t_start
            v = eval_fn(t)
            if not math.isfinite(v):
                prev = None
                continue
            if axis == "x":
                cur = (int(round(t)), int(round(v)))
            else:
                cur = (int(round(v)), int(round(t)))
            if prev is None:
                raw_pts.append(cur)
            elif cur != prev:
                # Only bridge if both endpoints are near/inside reasonable bounds to avoid massive off-screen spans
                if (
                    -width <= prev[0] <= 2 * width
                    and -height <= prev[1] <= 2 * height
                    and -width <= cur[0] <= 2 * width
                    and -height <= cur[1] <= 2 * height
                ):
                    raw_pts.extend(DesignerCore._bresenham_raw(prev[0], prev[1], cur[0], cur[1]))
                else:
                    raw_pts.append(cur)
            prev = cur

        return DesignerCore._stamp_points(raw_pts, width, height, thickness=thickness)

    @staticmethod
    def compute_scatter_tiles(
        grid: List[List[int]],
        x0: int,
        y0: int,
        x1: int,
        y1: int,
        density: float = 0.2,
        only_on_tile: Optional[int] = None,
        seed: Optional[int] = None,
    ) -> List[Tuple[int, int]]:
        """Randomly scatter tiles inside (x0, y0)-(x1, y1) with given probability density (0..1)."""
        h = len(grid)
        w = len(grid[0]) if h else 0
        if w == 0 or h == 0:
            return []
        d = max(0.0, min(1.0, float(density)))
        xa, xb = max(0, min(x0, x1)), min(w - 1, max(x0, x1))
        ya, yb = max(0, min(y0, y1)), min(h - 1, max(y0, y1))
        rng = random.Random(seed)
        pts: List[Tuple[int, int]] = []
        for ty in range(ya, yb + 1):
            for tx in range(xa, xb + 1):
                if only_on_tile is not None and grid[ty][tx] != only_on_tile:
                    continue
                if rng.random() < d:
                    pts.append((tx, ty))
        return pts

    @staticmethod
    def apply_tile_points_to_grid(
        grid: List[List[int]],
        points: List[Tuple[int, int]],
        tile_id: int,
    ) -> int:
        """Apply `tile_id` to all in-bounds `points` in `grid`. Returns number of tiles actually changed."""
        h = len(grid)
        w = len(grid[0]) if h else 0
        changed = 0
        for x, y in points:
            if 0 <= y < h and 0 <= x < w and grid[y][x] != tile_id:
                grid[y][x] = tile_id
                changed += 1
        return changed

    @staticmethod
    def replace_tiles_in_grid(
        grid: List[List[int]],
        from_tile: int,
        to_tile: int,
        rect: Optional[Tuple[int, int, int, int]] = None,
    ) -> int:
        """Replace all occurrences of `from_tile` with `to_tile` across whole map or optional rect (x0,y0,x1,y1)."""
        h = len(grid)
        w = len(grid[0]) if h else 0
        if w == 0 or h == 0 or from_tile == to_tile:
            return 0
        if rect is not None:
            x0, y0, x1, y1 = rect
            xa, xb = max(0, min(x0, x1)), min(w - 1, max(x0, x1))
            ya, yb = max(0, min(y0, y1)), min(h - 1, max(y0, y1))
        else:
            xa, xb, ya, yb = 0, w - 1, 0, h - 1
        changed = 0
        for ty in range(ya, yb + 1):
            for tx in range(xa, xb + 1):
                if grid[ty][tx] == from_tile:
                    grid[ty][tx] = to_tile
                    changed += 1
        return changed

    def _validate_tile_id(self, tile_id: int) -> None:
        valid = self.get_tile_map()
        if tile_id not in valid:
            raise ValueError(f"Invalid tile ID {tile_id}. Check data/tiles.json.")

    def place_map_rect(
        self,
        map_id: str,
        tile_id: int,
        x: int,
        y: int,
        w: int,
        h: int,
        anchor: str = "top_left",
        outline: bool = False,
        thickness: int = 1,
        symmetry: str = "none",
    ) -> Dict[str, Any]:
        self._validate_tile_id(tile_id)
        m = self.load_map(map_id)
        pts = self.compute_rect_tiles(m["width"], m["height"], x, y, w, h, anchor=anchor, outline=outline, thickness=thickness)
        pts = self.compute_symmetry_points(pts, m["width"], m["height"], symmetry=symmetry)
        changed = self.apply_tile_points_to_grid(m["grid"], pts, tile_id)
        self.save_map_grid(map_id, m["grid"], m["comments"])
        return {
            "map_id": map_id,
            "tile_id": tile_id,
            "anchor": anchor,
            "outline": bool(outline),
            "thickness": max(1, int(thickness)),
            "symmetry": symmetry,
            "target_count": len(pts),
            "changed_count": changed,
        }

    def place_map_line(
        self,
        map_id: str,
        tile_id: int,
        x0: int,
        y0: int,
        x1: int,
        y1: int,
        thickness: int = 1,
        symmetry: str = "none",
    ) -> Dict[str, Any]:
        self._validate_tile_id(tile_id)
        m = self.load_map(map_id)
        pts = self.compute_line_tiles(m["width"], m["height"], x0, y0, x1, y1, thickness=thickness)
        pts = self.compute_symmetry_points(pts, m["width"], m["height"], symmetry=symmetry)
        changed = self.apply_tile_points_to_grid(m["grid"], pts, tile_id)
        self.save_map_grid(map_id, m["grid"], m["comments"])
        return {
            "map_id": map_id,
            "tile_id": tile_id,
            "start": [x0, y0],
            "end": [x1, y1],
            "thickness": max(1, int(thickness)),
            "symmetry": symmetry,
            "target_count": len(pts),
            "changed_count": changed,
        }

    def place_map_curve(
        self,
        map_id: str,
        tile_id: int,
        func_type: str,
        params: Dict[str, Any],
        thickness: int = 1,
        symmetry: str = "none",
    ) -> Dict[str, Any]:
        self._validate_tile_id(tile_id)
        m = self.load_map(map_id)
        pts = self.compute_curve_tiles(m["width"], m["height"], func_type, params, thickness=thickness)
        pts = self.compute_symmetry_points(pts, m["width"], m["height"], symmetry=symmetry)
        changed = self.apply_tile_points_to_grid(m["grid"], pts, tile_id)
        self.save_map_grid(map_id, m["grid"], m["comments"])
        return {
            "map_id": map_id,
            "tile_id": tile_id,
            "func": func_type,
            "params": params,
            "thickness": max(1, int(thickness)),
            "symmetry": symmetry,
            "target_count": len(pts),
            "changed_count": changed,
        }

    def replace_map_tiles(
        self,
        map_id: str,
        from_tile: int,
        to_tile: int,
        rect: Optional[Tuple[int, int, int, int]] = None,
    ) -> Dict[str, Any]:
        self._validate_tile_id(from_tile)
        self._validate_tile_id(to_tile)
        m = self.load_map(map_id)
        changed = self.replace_tiles_in_grid(m["grid"], from_tile, to_tile, rect=rect)
        self.save_map_grid(map_id, m["grid"], m["comments"])
        return {
            "map_id": map_id,
            "from_tile": from_tile,
            "to_tile": to_tile,
            "rect": list(rect) if rect is not None else None,
            "changed_count": changed,
        }

    def scatter_map_tiles(
        self,
        map_id: str,
        tile_id: int,
        x0: int,
        y0: int,
        x1: int,
        y1: int,
        density: float = 0.2,
        only_on_tile: Optional[int] = None,
        seed: Optional[int] = None,
    ) -> Dict[str, Any]:
        self._validate_tile_id(tile_id)
        if only_on_tile is not None:
            self._validate_tile_id(only_on_tile)
        m = self.load_map(map_id)
        pts = self.compute_scatter_tiles(
            m["grid"], x0, y0, x1, y1, density=density, only_on_tile=only_on_tile, seed=seed
        )
        changed = self.apply_tile_points_to_grid(m["grid"], pts, tile_id)
        self.save_map_grid(map_id, m["grid"], m["comments"])
        return {
            "map_id": map_id,
            "tile_id": tile_id,
            "region": [x0, y0, x1, y1],
            "density": density,
            "only_on_tile": only_on_tile,
            "seed": seed,
            "target_count": len(pts),
            "changed_count": changed,
        }

    def resize_map(
        self, map_id: str, new_width: int, new_height: int, fill_tile: int = 0
    ) -> Dict[str, Any]:
        if new_width < 4 or new_height < 4 or new_width > 512 or new_height > 512:
            raise ValueError("new_width and new_height must be between 4 and 512")
        m = self.load_map(map_id)
        old_grid = m["grid"]
        old_h, old_w = m["height"], m["width"]
        new_grid = [[fill_tile for _ in range(new_width)] for _ in range(new_height)]
        for y in range(min(old_h, new_height)):
            for x in range(min(old_w, new_width)):
                new_grid[y][x] = old_grid[y][x]
        return self.save_map_grid(map_id, new_grid, m["comments"])

    def validate_maps(self) -> Dict[str, Any]:
        tile_map = self.get_tile_map()
        issues: List[str] = []
        maps_data = self.list_maps()
        map_ids = {m["id"] for m in maps_data}

        for m in maps_data:
            mid = m["id"]
            if not m["txt_exists"]:
                issues.append(f"[{mid}] Missing map txt file: {m['txt_path']}")
                continue
            loaded = self.load_map(mid)
            grid = loaded["grid"]
            w, h = loaded["width"], loaded["height"]
            for y, row in enumerate(grid):
                if len(row) != w:
                    issues.append(f"[{mid}] Row {y} length mismatch ({len(row)} != {w})")
                for x, tid in enumerate(row):
                    if tid not in tile_map:
                        issues.append(f"[{mid}] Unknown tile ID {tid} at ({x}, {y})")

            for warp in m.get("warps", []):
                wx, wy = warp["tile"]
                if not (0 <= wx < w and 0 <= wy < h):
                    issues.append(f"[{mid}] Warp out of bounds: ({wx}, {wy})")
                elif not tile_map.get(grid[wy][wx], {}).get("walkable", False):
                    issues.append(f"[{mid}] Warp ({wx}, {wy}) is on non-walkable tile {grid[wy][wx]}")
                if warp["target_map"] not in map_ids:
                    issues.append(f"[{mid}] Warp targets unknown map: {warp['target_map']}")
                if "interact_only" in warp and not isinstance(warp["interact_only"], bool):
                    issues.append(f"[{mid}] Warp ({wx}, {wy}) interact_only must be boolean")
                for wk in ("block_on_alert_event", "block_until_quest_completed", "block_toast_key"):
                    if wk in warp and not isinstance(warp.get(wk), str):
                        issues.append(f"[{mid}] Warp ({wx}, {wy}) {wk} must be string")

            for sp in m.get("monster_spawns", []):
                sx, sy = sp["tile"]
                if not (0 <= sx < w and 0 <= sy < h):
                    issues.append(f"[{mid}] Monster spawn out of bounds: ({sx}, {sy})")
                elif not tile_map.get(grid[sy][sx], {}).get("walkable", False):
                    issues.append(f"[{mid}] Monster spawn ({sx}, {sy}) is on non-walkable tile {grid[sy][sx]}")

            for reg in m.get("regions", []):
                rid = reg.get("id", "?")
                bounds = reg.get("bounds")
                if not isinstance(bounds, list) or len(bounds) < 4:
                    issues.append(f"[{mid}] Region '{rid}' missing valid bounds [x,y,w,h]")
                    continue
                rx, ry, rw, rh = int(bounds[0]), int(bounds[1]), int(bounds[2]), int(bounds[3])
                if rx < 0 or ry < 0 or rw <= 0 or rh <= 0 or rx + rw > w or ry + rh > h:
                    issues.append(f"[{mid}] Region '{rid}' bounds ({rx},{ry},{rw},{rh}) exceed map size {w}x{h}")

            bs = m.get("boss_spawn")
            if bs:
                bx, by = bs["tile"]
                if not (0 <= bx < w and 0 <= by < h):
                    issues.append(f"[{mid}] Boss spawn out of bounds: ({bx}, {by})")
                elif not tile_map.get(grid[by][bx], {}).get("walkable", False):
                    issues.append(f"[{mid}] Boss spawn ({bx}, {by}) is on non-walkable tile {grid[by][bx]}")

        return {"ok": len(issues) == 0, "checked_maps": len(maps_data), "issues": issues}

    # ==================================================================
    # 2. ART RESOURCE UPLOAD & MAPPING MANAGEMENT
    # ==================================================================
    def list_art_mappings(self) -> List[Dict[str, Any]]:
        entries: List[Dict[str, Any]] = []
        if not self.art_mapping_path.exists():
            return entries
        with open(self.art_mapping_path, "r", encoding="utf-8") as f:
            for line in f:
                s = line.strip()
                if not s or s.startswith("#"):
                    continue
                parts = s.split(maxsplit=1)
                if len(parts) < 2:
                    continue
                art_id = int(parts[0])
                rel_path = parts[1].strip()
                abs_path = self.root / rel_path
                exists = abs_path.exists()
                size_str = ""
                if exists:
                    try:
                        with Image.open(abs_path) as im:
                            size_str = f"{im.width}x{im.height}"
                    except Exception:
                        size_str = "invalid"
                entries.append({
                    "art_id": art_id,
                    "path": rel_path,
                    "category": self._guess_art_category(art_id),
                    "exists": exists,
                    "size": size_str,
                })
        entries.sort(key=lambda e: e["art_id"])
        return entries

    @staticmethod
    def _guess_art_category(art_id: int) -> str:
        for cat, (lo, hi, _, _) in ART_CATEGORIES.items():
            if lo <= art_id <= hi:
                return cat
        return "custom"

    def suggest_next_art_id(self, category: str) -> int:
        if category not in ART_CATEGORIES:
            raise ValueError(f"Unknown art category: {category}. Choose from {list(ART_CATEGORIES.keys())}")
        lo, hi, _, _ = ART_CATEGORIES[category]
        used = {e["art_id"] for e in self.list_art_mappings()}
        for candidate in range(lo, hi + 1):
            if candidate not in used:
                return candidate
        raise ValueError(f"No free Art IDs left in category '{category}' ({lo}..{hi})")

    def _save_art_mappings(self, entries: List[Dict[str, Any]]) -> None:
        sorted_entries = sorted(entries, key=lambda e: int(e["art_id"]))
        section_titles = {
            "tiles":      "# --- Tiles (1..99) ---",
            "characters": "# --- Player 8-Direction Sprite Sheets (101..199) ---",
            "monsters":   "# --- Field Monsters (201..299) ---",
            "boss":       "# --- Boss Monster (301..399) ---",
            "npcs":       "# --- NPCs (401..499) ---",
            "items":      "# --- Item Icons (501..599) ---",
            "effects":    "# --- Effects & UI Icons (601..699) ---",
            "props":      "# --- Map Objects & Props (701..799) ---",
            "custom":     "# --- Custom Art Resources ---",
        }
        grouped: Dict[str, List[Dict[str, Any]]] = {}
        for e in sorted_entries:
            cat = self._guess_art_category(int(e["art_id"]))
            grouped.setdefault(cat, []).append(e)

        lines = [
            "# Art Resource ID -> Relative File Path Mapping",
            "# Format: <ArtID> <RelativePath>",
            "# Game logic (ResourceManager) reads ONLY this file to load all textures.",
            "",
        ]
        order = list(ART_CATEGORIES.keys()) + ["custom"]
        for cat in order:
            if cat not in grouped:
                continue
            lines.append(section_titles.get(cat, f"# --- {cat} ---"))
            for e in grouped[cat]:
                lines.append(f"{int(e['art_id'])} {e['path']}")
            lines.append("")
        for cat, items in grouped.items():
            if cat in order:
                continue
            lines.append(section_titles.get(cat, f"# --- {cat} ---"))
            for e in items:
                lines.append(f"{int(e['art_id'])} {e['path']}")
            lines.append("")

        with open(self.art_mapping_path, "w", encoding="utf-8", newline="\n") as f:
            f.write("\n".join(lines).rstrip() + "\n")

    def _append_art_doc_entry(self, art_id: int, rel_path: str, size_str: str, concept: str) -> None:
        if not self.art_doc_path.exists():
            return
        with open(self.art_doc_path, "r", encoding="utf-8") as f:
            content = f.read()
        row = f"| `{art_id}` | `{rel_path}` | {size_str} | {concept or '기획자 툴을 통해 업로드된 에셋'} |"
        pattern = re.compile(rf"^\|\s*`{art_id}`\s*\|.*$", re.MULTILINE)
        if pattern.search(content):
            if concept:
                content = pattern.sub(lambda _m: row, content, count=1)
                with open(self.art_doc_path, "w", encoding="utf-8", newline="\n") as f:
                    f.write(content)
            return
        section_header = "\n### 3.8 툴로 추가 업로드된 아트 리소스\n| Art ID | 경로 | 규격 | 아트 컨셉 |\n| :---: | :--- | :---: | :--- |\n"
        if "### 3.8 툴로 추가 업로드된 아트 리소스" not in content:
            content = content.rstrip() + "\n" + section_header + row + "\n"
        else:
            content = content.rstrip() + "\n" + row + "\n"
        with open(self.art_doc_path, "w", encoding="utf-8", newline="\n") as f:
            f.write(content)

    def upload_art_resource(
        self,
        source_file: str | Path,
        category: str,
        art_id: Optional[int] = None,
        target_name: Optional[str] = None,
        resize: Optional[str] = None,
        concept: str = "",
        fulfill_request_id: Optional[str] = None,
        overwrite: bool = False,
    ) -> Dict[str, Any]:
        src = Path(source_file).resolve()
        if not src.exists():
            raise FileNotFoundError(f"Source image not found: {src}")
        if category not in ART_CATEGORIES:
            raise ValueError(f"Unknown category '{category}'. Valid: {list(ART_CATEGORIES.keys())}")

        if art_id is None:
            art_id = self.suggest_next_art_id(category)

        mappings = self.list_art_mappings()
        existing = next((e for e in mappings if e["art_id"] == art_id), None)
        if existing and not overwrite:
            raise ValueError(f"Art ID {art_id} already mapped to '{existing['path']}'. Pass overwrite=True to replace.")

        _, _, subdir, _ = ART_CATEGORIES[category]
        stem = target_name if target_name else src.stem
        stem = re.sub(r"[^a-zA-Z0-9_\-]", "_", stem)
        if not stem.lower().endswith(".png"):
            stem += ".png"
        rel_path = f"{subdir}/{stem}".replace("\\", "/")
        dst = self.root / rel_path
        dst.parent.mkdir(parents=True, exist_ok=True)

        with Image.open(src) as im:
            rgba = im.convert("RGBA")
            if resize:
                m = re.match(r"^(\d+)x(\d+)$", resize.lower().strip())
                if not m:
                    raise ValueError("resize must be formatted as WxH, e.g. 32x32 or 160x40")
                rgba = rgba.resize((int(m.group(1)), int(m.group(2))), Image.Resampling.NEAREST)
            rgba.save(dst, "PNG")
            final_size = f"{rgba.width}x{rgba.height}"

        if existing:
            existing["path"] = rel_path
        else:
            mappings.append({"art_id": art_id, "path": rel_path})
        self._save_art_mappings(mappings)
        self._append_art_doc_entry(art_id, rel_path, final_size, concept)

        fulfilled = None
        if fulfill_request_id:
            fulfilled = self.fulfill_art_request(fulfill_request_id, art_id, rel_path)

        return {
            "art_id": art_id,
            "category": category,
            "path": rel_path,
            "size": final_size,
            "fulfilled_request": fulfilled["request_id"] if fulfilled else None,
        }

    def remove_art_mapping(self, art_id: int, delete_file: bool = False) -> Dict[str, Any]:
        mappings = self.list_art_mappings()
        target = next((e for e in mappings if e["art_id"] == art_id), None)
        if not target:
            raise ValueError(f"Art ID {art_id} not found in art_mapping.txt")
        mappings = [e for e in mappings if e["art_id"] != art_id]
        self._save_art_mappings(mappings)
        if delete_file:
            p = self.root / target["path"]
            if p.exists():
                p.unlink()
        return {"removed_art_id": art_id, "path": target["path"], "deleted_file": delete_file}

    def verify_art_resources(self) -> Dict[str, Any]:
        entries = self.list_art_mappings()
        missing = [e for e in entries if not e["exists"]]
        return {
            "ok": len(missing) == 0,
            "total": len(entries),
            "missing_count": len(missing),
            "missing": missing,
        }

    # ==================================================================
    # 3. ART RESOURCE REQUIREMENTS QUEUE (data/art_requests.json)
    # ==================================================================
    def _load_art_requests_file(self) -> Dict[str, Any]:
        if not self.art_requests_path.exists():
            data = {"version": 1, "next_seq": 1, "requests": []}
            self._write_json(self.art_requests_path, data)
            return data
        return self._read_json(self.art_requests_path)

    def list_art_requests(self, status: str = "all") -> List[Dict[str, Any]]:
        data = self._load_art_requests_file()
        reqs = data.get("requests", [])
        if status and status != "all":
            reqs = [r for r in reqs if r.get("status") == status]
        return reqs

    def add_art_request(
        self,
        title: str,
        prompt: str,
        category: str = "items",
        size: Optional[str] = None,
        suggested_art_id: Optional[int] = None,
        target_path: str = "",
        notes: str = "",
    ) -> Dict[str, Any]:
        if not title.strip():
            raise ValueError("title is required")
        if not prompt.strip():
            raise ValueError("prompt (short description of required art) is required")
        if category not in ART_CATEGORIES:
            raise ValueError(f"Unknown category '{category}'. Valid: {list(ART_CATEGORIES.keys())}")

        data = self._load_art_requests_file()
        seq = int(data.get("next_seq", 1))
        req_id = f"REQ-{seq:03d}"

        if suggested_art_id is None:
            # Avoid colliding with existing mappings or already-pending suggested IDs
            used = {e["art_id"] for e in self.list_art_mappings()}
            used |= {
                int(r["suggested_art_id"])
                for r in data.get("requests", [])
                if r.get("status") == "pending" and r.get("suggested_art_id") is not None
            }
            lo, hi, subdir, default_sz = ART_CATEGORIES[category]
            for c in range(lo, hi + 1):
                if c not in used:
                    suggested_art_id = c
                    break
        else:
            _, _, subdir, default_sz = ART_CATEGORIES[category]

        if not size:
            size = default_sz
        if not target_path:
            slug = re.sub(r"[^a-zA-Z0-9_\-]", "_", title.lower()).strip("_") or f"asset_{suggested_art_id}"
            target_path = f"{subdir}/{slug}.png"

        ts = now_iso()
        record = {
            "request_id": req_id,
            "title": title.strip(),
            "category": category,
            "size": size.strip(),
            "suggested_art_id": suggested_art_id,
            "target_path": target_path.replace("\\", "/"),
            "prompt": prompt.strip(),
            "notes": notes.strip(),
            "status": "pending",
            "linked_art_id": None,
            "created_at": ts,
            "updated_at": ts,
        }
        data.setdefault("requests", []).append(record)
        data["next_seq"] = seq + 1
        self._write_json(self.art_requests_path, data)
        return record

    def update_art_request(self, request_id: str, updates: Dict[str, Any]) -> Dict[str, Any]:
        data = self._load_art_requests_file()
        rec = next((r for r in data.get("requests", []) if r["request_id"] == request_id), None)
        if not rec:
            raise ValueError(f"Art request not found: {request_id}")
        allowed = {"title", "category", "size", "suggested_art_id", "target_path", "prompt", "notes", "status", "linked_art_id"}
        for k, v in updates.items():
            if k in allowed:
                rec[k] = v
        if rec["status"] not in ("pending", "fulfilled", "cancelled"):
            raise ValueError("status must be pending, fulfilled, or cancelled")
        rec["updated_at"] = now_iso()
        self._write_json(self.art_requests_path, data)
        return rec

    def fulfill_art_request(
        self, request_id: str, art_id: int, final_path: Optional[str] = None
    ) -> Dict[str, Any]:
        updates: Dict[str, Any] = {"status": "fulfilled", "linked_art_id": int(art_id)}
        if final_path:
            updates["target_path"] = final_path.replace("\\", "/")
        return self.update_art_request(request_id, updates)

    def delete_art_request(self, request_id: str) -> Dict[str, Any]:
        data = self._load_art_requests_file()
        before = len(data.get("requests", []))
        data["requests"] = [r for r in data.get("requests", []) if r["request_id"] != request_id]
        if len(data["requests"]) == before:
            raise ValueError(f"Art request not found: {request_id}")
        self._write_json(self.art_requests_path, data)
        return {"deleted": request_id}

    # ------------------------------------------------------------------
    # 3B. AI IMAGE GENERATION PIPELINE (Pending Art Requests -> art_staging/)
    # ------------------------------------------------------------------
    def _art_gen_config_path(self) -> Path:
        return self.staging_dir / ".art_gen_config.json"

    def load_art_gen_config(self) -> Dict[str, Any]:
        p = self._art_gen_config_path()
        defaults: Dict[str, Any] = {
            "provider": "gemini_image",
            "model": ART_GEN_PROVIDERS["gemini_image"]["default_model"],
            "endpoint": "",
            "variants": 3,
            "remove_bg": True,
            "extra_style": "",
            "api_keys": {},
        }
        if not p.exists():
            return defaults
        try:
            saved = self._read_json(p)
            if isinstance(saved, dict):
                defaults.update({k: v for k, v in saved.items() if k in defaults})
                if not isinstance(defaults.get("api_keys"), dict):
                    defaults["api_keys"] = {}
        except Exception:
            pass
        return defaults

    def save_art_gen_config(self, config: Dict[str, Any]) -> Dict[str, Any]:
        cur = self.load_art_gen_config()
        for k in ("provider", "model", "endpoint", "variants", "remove_bg", "extra_style"):
            if k in config and config[k] is not None:
                cur[k] = config[k]
        if isinstance(config.get("api_keys"), dict):
            merged_keys = dict(cur.get("api_keys", {}))
            for pk, pv in config["api_keys"].items():
                if pv is not None:
                    merged_keys[pk] = str(pv).strip()
            cur["api_keys"] = merged_keys
        p = self._art_gen_config_path()
        p.parent.mkdir(parents=True, exist_ok=True)
        self._write_json(p, cur)
        return cur

    def resolve_art_gen_api_key(self, provider: str, explicit_key: Optional[str] = None) -> str:
        if explicit_key and explicit_key.strip():
            return explicit_key.strip()
        cfg = self.load_art_gen_config()
        saved_keys = cfg.get("api_keys", {})
        if isinstance(saved_keys, dict) and saved_keys.get(provider):
            return str(saved_keys[provider]).strip()
        # Share Gemini key across gemini_image and gemini_imagen
        if provider in ("gemini_image", "gemini_imagen") and isinstance(saved_keys, dict):
            alt = "gemini_imagen" if provider == "gemini_image" else "gemini_image"
            if saved_keys.get(alt):
                return str(saved_keys[alt]).strip()
        meta = ART_GEN_PROVIDERS.get(provider, {})
        for env_name in meta.get("env_keys", []):
            val = os.environ.get(env_name, "").strip()
            if val:
                return val
        return ""

    def list_art_gen_providers(self) -> List[Dict[str, Any]]:
        out: List[Dict[str, Any]] = []
        for pid, meta in ART_GEN_PROVIDERS.items():
            key = self.resolve_art_gen_api_key(pid)
            out.append({
                "provider": pid,
                "label": meta["label"],
                "default_model": meta["default_model"],
                "requires_key": bool(meta["requires_key"]),
                "has_key": bool(key),
                "env_keys": list(meta["env_keys"]),
                "default_endpoint": meta["default_endpoint"],
                "description": meta["description"],
            })
        return out

    @staticmethod
    def build_art_generation_prompt(
        req: Dict[str, Any],
        variant_index: int = 0,
        extra_style: str = "",
    ) -> Tuple[str, str]:
        """Expand a pending art requirement into a structured HD-2D pixel-art model prompt + short variant note."""
        category = req.get("category", "items")
        size = req.get("size", "") or ART_CATEGORIES.get(category, (0, 0, "", "32x32"))[3]
        base_prompt = str(req.get("prompt", "")).strip()
        title = str(req.get("title", "")).strip()

        v_label, v_directive = ART_GEN_VARIANT_STYLES[variant_index % len(ART_GEN_VARIANT_STYLES)]

        cat_rules = {
            "tiles": (
                f"Seamless top-down 2D RPG terrain tile ({size} target). "
                "Edge-to-edge full bleed square texture, no borders, no UI text, no watermark."
            ),
            "props": (
                f"Isolated 3/4 top-down 2D RPG map object/prop ({size} target), single centered object, "
                "solid flat pure white background (#FFFFFF), clean dark pixel outline, no ground shadow clutter, no text."
            ),
            "npcs": (
                f"Horizontal 4-frame idle animation sprite sheet ({size} target, 4 equal columns x 1 row) "
                "of ONE single Joseon RPG NPC facing forward, identical character size and baseline in all 4 frames, "
                "solid flat pure white background (#FFFFFF), crisp pixel art, no text or grid lines."
            ),
            "monsters": (
                f"Horizontal 4-frame animation sprite sheet ({size} target, 4 equal columns x 1 row) "
                "of ONE single Joseon fantasy monster, identical scale and baseline in all 4 frames, "
                "solid flat pure white background (#FFFFFF), crisp pixel art, no text or grid lines."
            ),
            "boss": (
                f"4-column x 2-row boss monster sprite sheet ({size} target, row 1 normal phase, row 2 enraged phase), "
                "solid flat pure white background (#FFFFFF), crisp HD-2D pixel art, no text."
            ),
            "characters": (
                f"4-column x 8-row 8-direction RPG character sprite sheet ({size} target), "
                "solid flat pure white background (#FFFFFF), crisp HD-2D pixel art, no text."
            ),
            "items": (
                f"Centered 2D RPG inventory item icon ({size} target), crisp pixel-art silhouette, "
                "solid flat pure white background (#FFFFFF), no text or frame."
            ),
            "effects": (
                f"Horizontal 4-frame combat VFX sprite strip ({size} target), glowing stylized Korean brush/elemental energy, "
                "solid flat black background (#000000), crisp pixel art, no text."
            ),
        }
        rule_text = cat_rules.get(category, f"2D top-down RPG pixel art asset ({size}), solid flat background, no text.")

        parts = [
            "Joseon dynasty Korean mountain fantasy 2D top-down RPG HD-2D pixel art (Chronicle of Mount Jangbaek).",
            f"Subject: {title}. {base_prompt}",
            f"Format & Framing: {rule_text}",
            f"Variation Direction: {v_directive}",
        ]
        if extra_style and extra_style.strip():
            parts.append(f"Additional Style Note: {extra_style.strip()}")
        return "\n".join(parts), v_label

    @staticmethod
    def _remove_border_background(im: Image.Image, tolerance: int = 38) -> Image.Image:
        """BFS flood-fill from outer border pixels matching corner background colors -> clean alpha 0."""
        rgba = im.convert("RGBA")
        w, h = rgba.size
        if w < 2 or h < 2:
            return rgba
        px = rgba.load()

        # If image already has substantial transparency (>15%), keep existing alpha intact
        alpha_zero = 0
        sample_step = max(1, (w * h) // 4000)
        sampled = 0
        for idx in range(0, w * h, sample_step):
            sx, sy = idx % w, idx // w
            sampled += 1
            if px[sx, sy][3] < 20:
                alpha_zero += 1
        if sampled > 0 and (alpha_zero / sampled) > 0.15:
            return rgba

        corners = [px[0, 0][:3], px[w - 1, 0][:3], px[0, h - 1][:3], px[w - 1, h - 1][:3]]
        tol_sq = tolerance * tolerance

        def matches_bg(rgb: Tuple[int, int, int]) -> bool:
            r, g, b = rgb
            for br, bg, bb in corners:
                if (r - br) ** 2 + (g - bg) ** 2 + (b - bb) ** 2 <= tol_sq:
                    return True
            return False

        visited = bytearray(w * h)
        q: deque[Tuple[int, int]] = deque()
        for x in range(w):
            for y in (0, h - 1):
                if matches_bg(px[x, y][:3]):
                    visited[y * w + x] = 1
                    q.append((x, y))
        for y in range(1, h - 1):
            for x in (0, w - 1):
                if matches_bg(px[x, y][:3]):
                    visited[y * w + x] = 1
                    q.append((x, y))

        while q:
            cx, cy = q.popleft()
            px[cx, cy] = (0, 0, 0, 0)
            for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                nx, ny = cx + dx, cy + dy
                if 0 <= nx < w and 0 <= ny < h:
                    nidx = ny * w + nx
                    if not visited[nidx] and matches_bg(px[nx, ny][:3]):
                        visited[nidx] = 1
                        q.append((nx, ny))
        return rgba

    @staticmethod
    def postprocess_generated_art(
        image: Image.Image,
        category: str,
        target_size: str,
        remove_bg: bool = True,
    ) -> Image.Image:
        """Remove flat studio background (when non-tile) and fit/resize sharply to target WxH RGBA."""
        rgba = image.convert("RGBA")
        if remove_bg and category != "tiles":
            rgba = DesignerCore._remove_border_background(rgba, tolerance=38)

        m = re.match(r"^\s*(\d+)\s*[xX]\s*(\d+)\s*$", str(target_size or ""))
        if not m:
            return rgba
        tw, th = int(m.group(1)), int(m.group(2))
        if tw <= 0 or th <= 0:
            return rgba

        # Single isolated sprites (props/items): trim empty margin and aspect-fit cleanly
        if category in ("props", "items") and remove_bg:
            bbox = rgba.getbbox()
            if bbox:
                cropped = rgba.crop(bbox)
                cw, ch = cropped.size
                pad = max(1, min(tw, th) // 16)
                avail_w = max(1, tw - pad * 2)
                avail_h = max(1, th - pad * 2)
                scale = min(avail_w / max(1, cw), avail_h / max(1, ch))
                nw = max(1, int(round(cw * scale)))
                nh = max(1, int(round(ch * scale)))
                resample = Image.Resampling.NEAREST if (cw <= tw and ch <= th) else Image.Resampling.LANCZOS
                resized = cropped.resize((nw, nh), resample)
                canvas = Image.new("RGBA", (tw, th), (0, 0, 0, 0))
                ox = (tw - nw) // 2
                # Props ground-align near bottom for Y-Sorting; items center cleanly
                oy = (th - nh - pad) if category == "props" else ((th - nh) // 2)
                canvas.paste(resized, (ox, max(0, oy)), resized)
                return canvas

        resample = Image.Resampling.NEAREST if (rgba.width <= tw and rgba.height <= th) else Image.Resampling.LANCZOS
        return rgba.resize((tw, th), resample)

    @staticmethod
    def _generate_dry_run_image(req: Dict[str, Any], variant_index: int) -> Image.Image:
        """Offline procedural pixel-art placeholder generator for zero-cost pipeline testing."""
        cat = req.get("category", "items")
        size = req.get("size", "") or ART_CATEGORIES.get(cat, (0, 0, "", "64x64"))[3]
        m = re.match(r"^\s*(\d+)\s*[xX]\s*(\d+)\s*$", size)
        tw, th = (int(m.group(1)), int(m.group(2))) if m else (64, 64)
        # Render at 2x so postprocess path is exercised realistically
        w, h = max(32, tw * 2), max(32, th * 2)
        bg = (44, 58, 48, 255) if cat == "tiles" else (255, 255, 255, 255)
        img = Image.new("RGBA", (w, h), bg)
        draw = ImageDraw.Draw(img)

        palettes = [
            ((176, 56, 48, 255), (235, 198, 92, 255), (42, 68, 108, 255)),
            ((46, 118, 96, 255), (222, 186, 110, 255), (62, 46, 78, 255)),
            ((64, 96, 152, 255), (244, 152, 64, 255), (144, 48, 62, 255)),
        ]
        c_main, c_acc, c_sub = palettes[variant_index % len(palettes)]

        if cat in ("npcs", "monsters", "effects") and tw >= th * 3:
            frames = 4
            fw = w // frames
            for fi in range(frames):
                cx = fi * fw + fw // 2
                bob = (fi % 2) * max(2, h // 24)
                r = max(6, min(fw, h) // 3)
                draw.ellipse([cx - r, h // 2 - r - bob, cx + r, h // 2 + r - bob], fill=c_main, outline=(28, 22, 18, 255), width=3)
                draw.rectangle([cx - r // 2, h // 2 - r - bob - r // 3, cx + r // 2, h // 2 - r - bob], fill=c_acc, outline=(28, 22, 18, 255), width=2)
                draw.rectangle([cx - r // 3, h // 2 + r // 3 - bob, cx + r // 3, h - max(4, h // 10)], fill=c_sub, outline=(28, 22, 18, 255), width=2)
        elif cat == "tiles":
            draw.rectangle([0, 0, w - 1, h - 1], fill=c_sub)
            step = max(8, w // 6)
            for y in range(0, h, step):
                for x in range(0, w, step):
                    col = c_main if ((x // step + y // step) % 2 == 0) else c_acc
                    draw.rectangle([x + 2, y + 2, x + step - 3, y + step - 3], fill=col)
        else:
            pad_x, pad_y = max(6, w // 6), max(6, h // 6)
            draw.rounded_rectangle([pad_x, pad_y, w - pad_x, h - pad_y], radius=max(4, min(w, h) // 8), fill=c_main, outline=(28, 22, 18, 255), width=4)
            draw.ellipse([w // 3, h // 4, 2 * w // 3, h // 2], fill=c_acc, outline=(28, 22, 18, 255), width=3)
            draw.rectangle([w // 3, h // 2 + 4, 2 * w // 3, h - pad_y - 4], fill=c_sub)
        return img

    def _call_art_gen_provider(
        self,
        provider: str,
        prompt: str,
        model: str,
        api_key: str,
        endpoint: str,
        req: Dict[str, Any],
        variant_index: int = 0,
        timeout_sec: int = 90,
    ) -> Image.Image:
        if provider not in ART_GEN_PROVIDERS:
            raise ValueError(f"Unsupported provider '{provider}'. Choose from: {', '.join(ART_GEN_PROVIDERS)}")

        if provider == "dry_run":
            return self._generate_dry_run_image(req, variant_index)

        meta = ART_GEN_PROVIDERS[provider]
        eff_model = (model or "").strip() or meta["default_model"]
        eff_key = self.resolve_art_gen_api_key(provider, api_key)
        if meta["requires_key"] and not eff_key:
            envs = " / ".join(meta["env_keys"])
            raise ValueError(f"Provider '{provider}' requires an API key (UI 입력 또는 환경변수 {envs}).")

        def _http_post_json(url: str, payload: Dict[str, Any], headers: Dict[str, str]) -> Dict[str, Any]:
            body = json.dumps(payload).encode("utf-8")
            req_obj = urllib.request.Request(url, data=body, headers=headers, method="POST")
            try:
                with urllib.request.urlopen(req_obj, timeout=timeout_sec) as resp:
                    raw = resp.read().decode("utf-8")
                    return json.loads(raw)
            except urllib.error.HTTPError as he:
                err_body = ""
                try:
                    err_body = he.read().decode("utf-8", errors="replace")[:400]
                except Exception:
                    pass
                raise RuntimeError(f"HTTP {he.code} from {provider}: {err_body or he.reason}") from he
            except urllib.error.URLError as ue:
                raise RuntimeError(f"Network error contacting {provider}: {ue.reason}") from ue

        if provider == "gemini_image":
            url = (endpoint or meta["default_endpoint"]).format(model=eff_model)
            payload = {
                "contents": [{"parts": [{"text": prompt}]}],
                "generationConfig": {"responseModalities": ["IMAGE", "TEXT"]},
            }
            data = _http_post_json(url, payload, {"Content-Type": "application/json", "x-goog-api-key": eff_key})
            for cand in data.get("candidates", []):
                for part in cand.get("content", {}).get("parts", []):
                    inline = part.get("inlineData") or part.get("inline_data")
                    if inline and inline.get("data"):
                        img_bytes = base64.b64decode(inline["data"])
                        return Image.open(io.BytesIO(img_bytes)).convert("RGBA")
            raise RuntimeError(f"Gemini response contained no image data: {json.dumps(data, ensure_ascii=False)[:300]}")

        if provider == "gemini_imagen":
            url = (endpoint or meta["default_endpoint"]).format(model=eff_model)
            payload = {
                "instances": [{"prompt": prompt}],
                "parameters": {"sampleCount": 1},
            }
            data = _http_post_json(url, payload, {"Content-Type": "application/json", "x-goog-api-key": eff_key})
            preds = data.get("predictions", [])
            if preds and preds[0].get("bytesBase64Encoded"):
                img_bytes = base64.b64decode(preds[0]["bytesBase64Encoded"])
                return Image.open(io.BytesIO(img_bytes)).convert("RGBA")
            raise RuntimeError(f"Imagen response contained no image bytes: {json.dumps(data, ensure_ascii=False)[:300]}")

        if provider == "openai":
            url = (endpoint or "").strip() or meta["default_endpoint"]
            payload = {
                "model": eff_model,
                "prompt": prompt,
                "n": 1,
                "size": "1024x1024",
            }
            if eff_model.startswith("dall-e"):
                payload["response_format"] = "b64_json"
            data = _http_post_json(
                url,
                payload,
                {"Content-Type": "application/json", "Authorization": f"Bearer {eff_key}"},
            )
            items = data.get("data", [])
            if items:
                if items[0].get("b64_json"):
                    img_bytes = base64.b64decode(items[0]["b64_json"])
                    return Image.open(io.BytesIO(img_bytes)).convert("RGBA")
                if items[0].get("url"):
                    with urllib.request.urlopen(items[0]["url"], timeout=timeout_sec) as r:
                        return Image.open(io.BytesIO(r.read())).convert("RGBA")
            raise RuntimeError(f"OpenAI response contained no image: {json.dumps(data, ensure_ascii=False)[:300]}")

        if provider == "sd_webui":
            url = (endpoint or "").strip() or meta["default_endpoint"]
            payload = {
                "prompt": prompt,
                "negative_prompt": "blurry, 3d render, photo, watermark, text, logo, frame, messy background",
                "width": 512,
                "height": 512,
                "steps": 24,
                "cfg_scale": 7.0,
            }
            data = _http_post_json(url, payload, {"Content-Type": "application/json"})
            imgs = data.get("images", [])
            if imgs:
                raw_b64 = imgs[0].split(",", 1)[-1]
                img_bytes = base64.b64decode(raw_b64)
                return Image.open(io.BytesIO(img_bytes)).convert("RGBA")
            raise RuntimeError("SD WebUI response contained no images")

        raise ValueError(f"Unhandled provider: {provider}")

    def generate_art_for_request(
        self,
        request_id: str,
        provider: str = "gemini_image",
        model: str = "",
        api_key: Optional[str] = None,
        endpoint: str = "",
        variants: int = 3,
        remove_bg: bool = True,
        extra_style: str = "",
        session_id: Optional[str] = None,
        progress_callback=None,
        cancel_event=None,
    ) -> Dict[str, Any]:
        """Generate 1..N art candidates for a pending art_request and register them into art_staging/."""
        req = next((r for r in self.list_art_requests("all") if r["request_id"] == request_id), None)
        if req is None:
            raise ValueError(f"Art request not found: {request_id}")

        v_count = max(1, min(6, int(variants)))
        category = req["category"]
        target_size = req.get("size") or ART_CATEGORIES[category][3]
        art_id = req.get("suggested_art_id")
        target_path = str(req.get("target_path", "")).strip()
        target_name = Path(target_path).stem if target_path else f"req_{request_id.lower().replace('-', '_')}"

        sid = session_id or re.sub(r"[^a-zA-Z0-9_\-]", "_", target_name).strip("_") or request_id.lower().replace("-", "_")
        sdir = self._stage_session_dir(sid)
        if not (sdir / "manifest.json").exists():
            self.create_art_stage_session(
                session_id=sid,
                category=category,
                art_id=int(art_id) if art_id is not None else None,
                target_name=target_name,
                target_size=target_size,
                concept=req.get("title", ""),
                fulfill_request_id=request_id,
                prompt=req.get("prompt", ""),
                notes=f"AI 생성 ({provider})",
            )

        # Determine next round number if session already has candidates
        _, cur_manifest = self._load_stage_manifest(sid)
        existing_labels = {c.get("label", "") for c in cur_manifest.get("candidates", [])}
        rnd = 1
        while any(lbl.startswith(f"v{rnd}_") for lbl in existing_labels):
            rnd += 1

        eff_model = (model or "").strip() or ART_GEN_PROVIDERS.get(provider, {}).get("default_model", "")
        added_candidates: List[Dict[str, Any]] = []
        errors: List[str] = []
        preview_sheet = ""

        for vi in range(v_count):
            if cancel_event is not None and cancel_event.is_set():
                errors.append("사용자에 의해 취소되었습니다.")
                break
            letter = chr(ord("A") + (vi % 26))
            lbl = f"v{rnd}_{letter}"
            full_prompt, v_note = self.build_art_generation_prompt(req, variant_index=vi, extra_style=extra_style)
            if progress_callback:
                progress_callback(f"[{request_id}] {lbl} 생성 요청 중 ({provider} / {eff_model})...", vi, v_count)
            try:
                raw_img = self._call_art_gen_provider(
                    provider=provider,
                    prompt=full_prompt,
                    model=eff_model,
                    api_key=api_key or "",
                    endpoint=endpoint,
                    req=req,
                    variant_index=vi,
                )
                processed = self.postprocess_generated_art(raw_img, category, target_size, remove_bg=remove_bg)
                tmp_png = sdir / f"_tmp_{lbl}.png"
                processed.save(tmp_png, format="PNG")
                try:
                    res = self.add_art_stage_candidate(
                        session_id=sid,
                        source_file=tmp_png,
                        label=lbl,
                        prompt=f"{v_note} | {provider}:{eff_model}",
                        notes=f"Auto-generated for {request_id}",
                        resize=target_size,
                    )
                    preview_sheet = res.get("preview_sheet", preview_sheet)
                    added_candidates.append(res["candidate"])
                finally:
                    if tmp_png.exists():
                        tmp_png.unlink()
                if progress_callback:
                    progress_callback(f"[{request_id}] {lbl} 완료 ({target_size})", vi + 1, v_count)
            except Exception as e:
                errors.append(f"{lbl}: {e}")
                if progress_callback:
                    progress_callback(f"[{request_id}] {lbl} 실패: {e}", vi + 1, v_count)

        return {
            "ok": len(added_candidates) > 0 and len(errors) == 0,
            "request_id": request_id,
            "title": req.get("title", ""),
            "session_id": sid,
            "provider": provider,
            "model": eff_model,
            "target_size": target_size,
            "generated_count": len(added_candidates),
            "candidates": added_candidates,
            "preview_sheet": preview_sheet,
            "errors": errors,
        }

    def generate_pending_art_requests(
        self,
        request_ids: Optional[List[str]] = None,
        provider: str = "gemini_image",
        model: str = "",
        api_key: Optional[str] = None,
        endpoint: str = "",
        variants: int = 3,
        remove_bg: bool = True,
        extra_style: str = "",
        progress_callback=None,
        cancel_event=None,
    ) -> Dict[str, Any]:
        """Batch-generate art drafts into art_staging/ for selected or all pending art_requests."""
        pending = self.list_art_requests("pending")
        if request_ids:
            id_set = set(request_ids)
            targets = [r for r in self.list_art_requests("all") if r["request_id"] in id_set]
        else:
            targets = pending

        results: List[Dict[str, Any]] = []
        total_steps = max(1, len(targets) * max(1, int(variants)))
        completed_steps = 0

        for idx, req in enumerate(targets):
            if cancel_event is not None and cancel_event.is_set():
                break
            rid = req["request_id"]

            def _sub_cb(msg: str, cur_v: int, _tot_v: int, _base: int = idx * max(1, int(variants))):
                if progress_callback:
                    progress_callback(f"({idx + 1}/{len(targets)}) {msg}", _base + cur_v, total_steps)

            r = self.generate_art_for_request(
                request_id=rid,
                provider=provider,
                model=model,
                api_key=api_key,
                endpoint=endpoint,
                variants=variants,
                remove_bg=remove_bg,
                extra_style=extra_style,
                progress_callback=_sub_cb,
                cancel_event=cancel_event,
            )
            results.append(r)
            completed_steps = (idx + 1) * max(1, int(variants))

        succeeded = sum(1 for r in results if r["generated_count"] > 0)
        failed = sum(1 for r in results if r["errors"])
        return {
            "ok": succeeded == len(targets) and failed == 0,
            "provider": provider,
            "requested_count": len(targets),
            "succeeded_count": succeeded,
            "failed_count": failed,
            "results": results,
        }

    # ==================================================================
    # 4. DESIGN DOCUMENT (JSON) VIEWER, SEARCH & EDITOR
    # ==================================================================
    def list_design_docs(self) -> List[Dict[str, Any]]:
        out = []
        for key, spec in DESIGN_DOCS.items():
            raw = self._read_json(spec["file"])
            mode = spec["mode"]
            if mode == "list":
                count = len(raw.get(spec["collection"], []))
            elif mode == "kv":
                count = len(raw.get(spec["collection"], {}))
            else:
                count = len(raw)
            out.append({
                "doc": key,
                "label": spec["label"],
                "file": spec["file"],
                "mode": mode,
                "count": count,
            })
        return out

    def load_design_doc(self, doc_key: str) -> Dict[str, Any]:
        if doc_key not in DESIGN_DOCS:
            raise ValueError(f"Unknown design doc '{doc_key}'. Valid: {list(DESIGN_DOCS.keys())}")
        spec = DESIGN_DOCS[doc_key]
        raw = self._read_json(spec["file"])
        return {"doc": doc_key, "spec": spec, "raw": raw}

    def save_design_doc(self, doc_key: str, raw: Any) -> Dict[str, Any]:
        if doc_key not in DESIGN_DOCS:
            raise ValueError(f"Unknown design doc '{doc_key}'")
        spec = DESIGN_DOCS[doc_key]
        self._write_json(spec["file"], raw)
        return {"saved": doc_key, "file": spec["file"]}

    def get_doc_records(self, doc_key: str) -> List[Tuple[str, str, Any]]:
        """Returns list of (record_id_str, display_label, record_value)."""
        loaded = self.load_design_doc(doc_key)
        spec = loaded["spec"]
        raw = loaded["raw"]
        mode = spec["mode"]
        records: List[Tuple[str, str, Any]] = []

        if mode == "list":
            id_f = spec["id_field"]
            name_f = spec["name_field"]
            for item in raw.get(spec["collection"], []):
                rid = str(item.get(id_f, ""))
                rname = str(item.get(name_f, "")) if name_f else ""
                label = f"{rid}  —  {rname}" if rname and rname != rid else rid
                records.append((rid, label, item))
        elif mode == "kv":
            for k, v in raw.get(spec["collection"], {}).items():
                preview = str(v).replace("\n", " ")[:36]
                records.append((str(k), f"{k}  =  {preview}", {"key": k, "value": v}))
        else:  # object (player.json)
            records.append(("player", str(raw.get("name", "player")), raw))
        return records

    def get_doc_record(self, doc_key: str, record_id: Optional[str] = None) -> Any:
        records = self.get_doc_records(doc_key)
        if record_id is None:
            return [r[2] for r in records]
        for rid, _, val in records:
            if rid == str(record_id):
                return val
        raise ValueError(f"Record '{record_id}' not found in '{doc_key}'")

    def search_design_docs(self, query: str, doc_key: Optional[str] = None) -> List[Dict[str, Any]]:
        q = query.strip().lower()
        targets = [doc_key] if doc_key else list(DESIGN_DOCS.keys())
        hits: List[Dict[str, Any]] = []

        for dk in targets:
            if dk not in DESIGN_DOCS:
                raise ValueError(f"Unknown design doc '{dk}'")
            for rid, label, val in self.get_doc_records(dk):
                serialized = json.dumps(val, ensure_ascii=False).lower()
                if not q or q in rid.lower() or q in label.lower() or q in serialized:
                    matched_fields = []
                    if isinstance(val, dict):
                        for fk, fv in val.items():
                            if q and (q in str(fk).lower() or q in json.dumps(fv, ensure_ascii=False).lower()):
                                matched_fields.append(fk)
                    hits.append({
                        "doc": dk,
                        "record_id": rid,
                        "label": label,
                        "matched_fields": matched_fields,
                        "record": val,
                    })
        return hits

    @staticmethod
    def _coerce_value(existing_val: Any, new_val_str: Any) -> Any:
        if not isinstance(new_val_str, str):
            return new_val_str
        s = new_val_str.strip()
        # Try JSON parsing for lists/dicts/booleans/null/numbers
        if isinstance(existing_val, bool):
            if s.lower() in ("true", "1", "yes"):
                return True
            if s.lower() in ("false", "0", "no"):
                return False
            raise ValueError(f"Invalid boolean value: {new_val_str}")
        if isinstance(existing_val, int) and not isinstance(existing_val, bool):
            return int(s)
        if isinstance(existing_val, float):
            return float(s)
        if isinstance(existing_val, (list, dict)) or existing_val is None:
            return json.loads(s)
        # If target type is unknown/string, check if JSON literal was explicitly supplied only when existing is None
        return new_val_str

    def update_doc_record(
        self,
        doc_key: str,
        record_id: str,
        updates: Dict[str, Any],
        coerce: bool = True,
    ) -> Dict[str, Any]:
        loaded = self.load_design_doc(doc_key)
        spec = loaded["spec"]
        raw = loaded["raw"]
        mode = spec["mode"]

        if mode == "list":
            id_f = spec["id_field"]
            coll = raw.get(spec["collection"], [])
            target = next((it for it in coll if str(it.get(id_f)) == str(record_id)), None)
            if target is None:
                raise ValueError(f"Record '{record_id}' not found in '{doc_key}'")
            for k, v in updates.items():
                if coerce and k in target:
                    target[k] = self._coerce_value(target[k], v)
                else:
                    target[k] = v
            self.save_design_doc(doc_key, raw)
            return {"doc": doc_key, "record_id": str(target.get(id_f)), "record": target}

        if mode == "kv":
            coll = raw.get(spec["collection"], {})
            if record_id not in coll and "key" not in updates:
                raise ValueError(f"String key '{record_id}' not found in '{doc_key}'")
            new_key = str(updates.get("key", record_id))
            new_val = str(updates.get("value", coll.get(record_id, "")))
            if new_key != record_id and record_id in coll:
                del coll[record_id]
            coll[new_key] = new_val
            self.save_design_doc(doc_key, raw)
            return {"doc": doc_key, "record_id": new_key, "record": {"key": new_key, "value": new_val}}

        # mode == "object" (player.json)
        for k, v in updates.items():
            if coerce and k in raw:
                raw[k] = self._coerce_value(raw[k], v)
            else:
                raw[k] = v
        self.save_design_doc(doc_key, raw)
        return {"doc": doc_key, "record_id": "player", "record": raw}

    def add_doc_record(self, doc_key: str, record: Dict[str, Any]) -> Dict[str, Any]:
        loaded = self.load_design_doc(doc_key)
        spec = loaded["spec"]
        raw = loaded["raw"]
        mode = spec["mode"]

        if mode == "list":
            id_f = spec["id_field"]
            if id_f not in record:
                raise ValueError(f"New record for '{doc_key}' must include '{id_f}'")
            coll = raw.setdefault(spec["collection"], [])
            new_id = str(record[id_f])
            if any(str(it.get(id_f)) == new_id for it in coll):
                raise ValueError(f"Duplicate ID '{new_id}' in '{doc_key}'")
            coll.append(record)
            self.save_design_doc(doc_key, raw)
            return {"doc": doc_key, "record_id": new_id, "record": record}

        if mode == "kv":
            if "key" not in record or "value" not in record:
                raise ValueError("New string entry must include 'key' and 'value'")
            coll = raw.setdefault(spec["collection"], {})
            k = str(record["key"])
            if k in coll:
                raise ValueError(f"Duplicate string key '{k}'")
            coll[k] = str(record["value"])
            self.save_design_doc(doc_key, raw)
            return {"doc": doc_key, "record_id": k, "record": {"key": k, "value": coll[k]}}

        raise ValueError(f"Cannot add multiple records to single-object doc '{doc_key}'")

    def delete_doc_record(self, doc_key: str, record_id: str) -> Dict[str, Any]:
        loaded = self.load_design_doc(doc_key)
        spec = loaded["spec"]
        raw = loaded["raw"]
        mode = spec["mode"]

        if mode == "list":
            id_f = spec["id_field"]
            coll = raw.get(spec["collection"], [])
            before = len(coll)
            raw[spec["collection"]] = [it for it in coll if str(it.get(id_f)) != str(record_id)]
            if len(raw[spec["collection"]]) == before:
                raise ValueError(f"Record '{record_id}' not found in '{doc_key}'")
            self.save_design_doc(doc_key, raw)
            return {"doc": doc_key, "deleted": record_id}

        if mode == "kv":
            coll = raw.get(spec["collection"], {})
            if record_id not in coll:
                raise ValueError(f"String key '{record_id}' not found in '{doc_key}'")
            del coll[record_id]
            self.save_design_doc(doc_key, raw)
            return {"doc": doc_key, "deleted": record_id}

        raise ValueError(f"Cannot delete root object of '{doc_key}'")

    def make_record_template(self, doc_key: str) -> Dict[str, Any]:
        """Creates a sensible default template cloned from existing records for UI 'Add New'."""
        records = self.get_doc_records(doc_key)
        if doc_key == "strings":
            return {"key": "custom.new_key", "value": "새 텍스트"}
        if doc_key == "tiles":
            used = [int(r[2]["id"]) for r in records]
            next_id = max(used) + 1 if used else 0
            return {
                "id": next_id,
                "key": f"tile_{next_id}",
                "name": f"새 타일 {next_id}",
                "art_id": 1,
                "walkable": True,
                "special": "none",
                "concept": "타일 아트 컨셉 설명",
            }
        if records and isinstance(records[0][2], dict):
            tpl = copy.deepcopy(records[0][2])
            if "id" in tpl:
                tpl["id"] = f"new_{doc_key}_{len(records) + 1}"
            if "name" in tpl:
                tpl["name"] = f"신규 {doc_key}"
            if "title" in tpl:
                tpl["title"] = f"신규 퀘스트"
            return tpl
        return {"id": f"new_{doc_key}"}

    def validate_all_docs(self) -> Dict[str, Any]:
        issues: List[str] = []
        art_ids = {e["art_id"] for e in self.list_art_mappings() if e["exists"]}

        items = {it["id"]: it for it in self._read_json("data/items.json").get("items", [])}
        monsters = {m["id"]: m for m in self._read_json("data/monsters.json").get("monsters", [])}
        bosses = {b["id"]: b for b in self._read_json("data/bosses.json").get("bosses", [])}
        npcs = {n["id"]: n for n in self._read_json("data/npcs.json").get("npcs", [])}
        maps = {m["id"]: m for m in self._read_json("data/maps.json").get("maps", [])}
        quests = self._read_json("data/quests.json").get("quests", [])
        tiles = self._read_json("data/tiles.json").get("tiles", [])

        for t in tiles:
            if t.get("art_id") not in art_ids:
                issues.append(f"[tiles.json] Tile {t.get('id')} references missing art_id {t.get('art_id')}")
        for it in items.values():
            if it.get("art_id") not in art_ids:
                issues.append(f"[items.json] Item '{it['id']}' references missing art_id {it.get('art_id')}")
            vis = it.get("visual")
            if isinstance(vis, dict):
                wart = vis.get("weapon_art_id")
                if wart is not None and int(wart) > 0 and int(wart) not in art_ids:
                    issues.append(f"[items.json] Item '{it['id']}' visual.weapon_art_id references missing art_id {wart}")
        for m in monsters.values():
            if m.get("art_id") not in art_ids:
                issues.append(f"[monsters.json] Monster '{m['id']}' references missing art_id {m.get('art_id')}")
            if "default_aggressive" not in m or not isinstance(m.get("default_aggressive"), bool):
                issues.append(f"[monsters.json] Monster '{m['id']}' must explicitly define boolean 'default_aggressive'")
            if "aggro_trigger_flag" in m and not isinstance(m.get("aggro_trigger_flag"), str):
                issues.append(f"[monsters.json] Monster '{m['id']}' aggro_trigger_flag must be string")
            if "is_named" in m and not isinstance(m.get("is_named"), bool):
                issues.append(f"[monsters.json] Monster '{m['id']}' is_named must be boolean")
            for di, dr in enumerate(m.get("drop_table", []) or []):
                if not isinstance(dr, dict):
                    issues.append(f"[monsters.json] Monster '{m['id']}' drop_table[{di}] must be object")
                    continue
                did = dr.get("item_id", "")
                if did not in items:
                    issues.append(f"[monsters.json] Monster '{m['id']}' drop_table[{di}] references unknown item '{did}'")
                ch = dr.get("chance", 0.0)
                if not isinstance(ch, (int, float)) or ch < 0.0 or ch > 1.0:
                    issues.append(f"[monsters.json] Monster '{m['id']}' drop_table[{di}] chance must be in [0.0, 1.0]")
                mn = int(dr.get("min_count", 1))
                mx = int(dr.get("max_count", mn))
                if mn < 1 or mx < mn:
                    issues.append(f"[monsters.json] Monster '{m['id']}' drop_table[{di}] invalid min/max count ({mn}..{mx})")
        for b in bosses.values():
            if b.get("art_id") not in art_ids:
                issues.append(f"[bosses.json] Boss '{b['id']}' references missing art_id {b.get('art_id')}")
            if b.get("drop_item_id") and b["drop_item_id"] not in items:
                issues.append(f"[bosses.json] Boss '{b['id']}' drops unknown item '{b['drop_item_id']}'")
        for n in npcs.values():
            if n.get("art_id") not in art_ids:
                issues.append(f"[npcs.json] NPC '{n['id']}' references missing art_id {n.get('art_id')}")
            if n.get("map_id") not in maps:
                issues.append(f"[npcs.json] NPC '{n['id']}' references unknown map '{n.get('map_id')}'")
            for sid in n.get("shop_items", []):
                if sid not in items:
                    issues.append(f"[npcs.json] NPC '{n['id']}' sells unknown item '{sid}'")
        tile_specials = {t.get("special", "none") for t in tiles}
        interactable_targets = set()
        for mp in maps.values():
            for itb in mp.get("interactables", []):
                if itb.get("quest_target_id"):
                    interactable_targets.add(itb["quest_target_id"])
                if itb.get("group_id"):
                    interactable_targets.add(itb["group_id"])
                if itb.get("id"):
                    interactable_targets.add(itb["id"])
                if itb.get("art_id", 0) > 0 and itb["art_id"] not in art_ids:
                    issues.append(f"[maps.json] Map '{mp['id']}' object '{itb.get('id')}' references missing art_id {itb['art_id']}")
                if itb.get("lit_art_id", 0) > 0 and itb["lit_art_id"] not in art_ids:
                    issues.append(f"[maps.json] Map '{mp['id']}' object '{itb.get('id')}' references missing lit_art_id {itb['lit_art_id']}")
        for q in quests:
            if not q.get("system_issued", False) and q.get("giver_npc_id") not in npcs:
                issues.append(f"[quests.json] Quest '{q['id']}' unknown giver_npc_id '{q.get('giver_npc_id')}'")
            turnin_npc = q.get("turnin_npc_id", "")
            if turnin_npc and turnin_npc not in npcs:
                issues.append(f"[quests.json] Quest '{q['id']}' unknown turnin_npc_id '{turnin_npc}'")
            if "auto_complete" in q and not isinstance(q.get("auto_complete"), bool):
                issues.append(f"[quests.json] Quest '{q['id']}' auto_complete must be boolean")
            for ch in q.get("choices", []):
                if not isinstance(ch, dict) or not ch.get("id") or not ch.get("label"):
                    issues.append(f"[quests.json] Quest '{q['id']}' has invalid choice entry")
            for obj in q.get("objectives", []):
                otype = obj.get("type", "kill")
                tid = obj.get("target_id")
                if obj.get("reward_item_id") and obj["reward_item_id"] not in items:
                    issues.append(f"[quests.json] Quest '{q['id']}' objective unknown reward_item_id '{obj['reward_item_id']}'")
                if otype == "kill":
                    if tid not in monsters and tid not in bosses:
                        issues.append(f"[quests.json] Quest '{q['id']}' unknown kill target_id '{tid}'")
                elif otype == "talk":
                    if tid not in npcs:
                        issues.append(f"[quests.json] Quest '{q['id']}' unknown talk npc target_id '{tid}'")
                elif otype == "deliver":
                    if tid not in items:
                        issues.append(f"[quests.json] Quest '{q['id']}' unknown deliver item target_id '{tid}'")
                elif otype == "gather":
                    if tid not in tile_specials:
                        issues.append(f"[quests.json] Quest '{q['id']}' unknown gather tile special '{tid}'")
                elif otype in ("stealth", "puzzle", "escort", "clue"):
                    if interactable_targets and tid not in interactable_targets:
                        issues.append(f"[quests.json] Quest '{q['id']}' {otype} target_id '{tid}' not found in any map interactables")
                    alt_k = obj.get("alt_kill_target_id", "")
                    if alt_k and alt_k not in monsters and alt_k not in bosses:
                        issues.append(f"[quests.json] Quest '{q['id']}' alt_kill_target_id '{alt_k}' unknown")
                else:
                    issues.append(f"[quests.json] Quest '{q['id']}' unknown objective type '{otype}'")
            if q.get("reward_item_id") and q["reward_item_id"] not in items:
                issues.append(f"[quests.json] Quest '{q['id']}' unknown reward_item_id '{q['reward_item_id']}'")
            for fk in ("on_accept_world_flag", "on_complete_world_flag", "world_flag_toast_key"):
                if fk in q and not isinstance(q.get(fk), str):
                    issues.append(f"[quests.json] Quest '{q['id']}' {fk} must be string")

        map_check = self.validate_maps()
        issues.extend(map_check["issues"])

        art_check = self.verify_art_resources()
        for miss in art_check["missing"]:
            issues.append(f"[art_mapping.txt] Missing file for Art ID {miss['art_id']}: {miss['path']}")

        ui_check = self.validate_ui_layout()
        issues.extend(ui_check["issues"])

        # Validate data/skills.json (atomic effect registry names, costs, slot config, art_ids)
        skill_check = self.validate_skills()
        issues.extend(skill_check["issues"])

        # Validate data/weapon_sockets.json (per-sheet hand socket coordinates & Art IDs)
        sock_check = self.validate_weapon_sockets()
        issues.extend(sock_check["issues"])

        # Validate data/bosses.json atomic-action behavior trees (RL MDP action space)
        bt_check = self.validate_boss_bts()
        issues.extend(bt_check["issues"])

        # Validate data/audio.json (ASCII filenames, file presence, map/boss target references)
        audio_check = self.verify_audio_resources()
        issues.extend(audio_check["issues"])

        return {"ok": len(issues) == 0, "issue_count": len(issues), "issues": issues}

    # ==================================================================
    # 5 & 6. LOBBY SCREEN & IN-PLAY UI (HUD) LAYOUT EDITOR (data/ui_layout.json)
    # ==================================================================
    @staticmethod
    def default_ui_layout() -> Dict[str, Any]:
        return {
            "reference_width": 1280,
            "reference_height": 720,
            "lobby": {
                "bg_top_color": [18, 22, 34, 255],
                "bg_bottom_color": [38, 20, 26, 255],
                "elements": [
                    {"id": "hero_art", "label": "대표 캐릭터/보스 아트", "type": "sprite", "visible": True, "x": 575, "y": 55, "width": 130, "height": 130, "art_id": 301, "frame_w": 80, "frame_h": 80, "color": [255, 255, 255, 255]},
                    {"id": "title_text", "label": "메인 타이틀 텍스트", "type": "text", "visible": True, "x": 240, "y": 195, "width": 800, "height": 50, "text_key": "title.main", "text": "", "font_size": 42, "align": "center", "color": [255, 203, 0, 255]},
                    {"id": "subtitle_text", "label": "서브 타이틀 텍스트", "type": "text", "visible": True, "x": 240, "y": 248, "width": 800, "height": 26, "text_key": "title.subtitle", "text": "", "font_size": 17, "align": "center", "color": [210, 205, 195, 255]},
                    {"id": "guide_card", "label": "조작 안내 카드", "type": "guide_card", "visible": True, "x": 315, "y": 288, "width": 650, "height": 165, "font_size": 15, "bg_color": [15, 18, 28, 210], "border_color": [160, 140, 95, 200], "color": [245, 245, 245, 255], "text_keys": ["title.guide_1", "title.guide_2", "title.guide_3", "title.guide_4", "title.guide_5"]},
                    {"id": "name_input", "label": "캐릭터 이름 입력창", "type": "name_input", "visible": True, "x": 420, "y": 472, "width": 440, "height": 46, "text_key": "title.name_label", "text": "", "font_size": 18, "bg_color": [22, 26, 40, 235], "border_color": [180, 160, 110, 230], "color": [255, 255, 255, 255]},
                    {"id": "start_button", "label": "새 게임 시작 버튼", "type": "button", "action": "start_game", "visible": True, "x": 270, "y": 546, "width": 230, "height": 50, "text_key": "title.start_btn", "text": "", "font_size": 16, "bg_color": [140, 48, 42, 255], "hover_color": [185, 65, 55, 255], "border_color": [200, 185, 145, 220], "color": [255, 255, 255, 255]},
                    {"id": "continue_button", "label": "이어하기 버튼", "type": "button", "action": "continue_game", "visible": True, "x": 525, "y": 546, "width": 230, "height": 50, "text_key": "title.continue_btn", "text": "", "font_size": 16, "bg_color": [46, 98, 138, 255], "hover_color": [64, 132, 182, 255], "border_color": [200, 185, 145, 220], "color": [255, 255, 255, 255]},
                    {"id": "settings_button", "label": "조작키 설정 버튼", "type": "button", "action": "open_settings", "visible": True, "x": 780, "y": 546, "width": 230, "height": 50, "text_key": "title.settings_btn", "text": "", "font_size": 16, "bg_color": [62, 68, 86, 255], "hover_color": [88, 96, 122, 255], "border_color": [200, 185, 145, 220], "color": [255, 255, 255, 255]},
                ],
            },
            "hud": {
                "widgets": [
                    {"id": "player_status", "label": "플레이어 상태창 (HP/MP/기력/EXP/골드/방향)", "group": "hud", "visible": True, "x": 14, "y": 14, "width": 295, "height": 176, "bg_color": [14, 16, 24, 215], "border_color": [130, 118, 92, 220], "accent_color": [255, 203, 0, 255]},
                    {"id": "map_banner", "label": "현재 지역 배너", "group": "hud", "visible": True, "x": 510, "y": 14, "width": 260, "height": 32, "bg_color": [14, 16, 24, 215], "border_color": [130, 118, 92, 220], "accent_color": [255, 255, 255, 255]},
                    {"id": "boss_bar", "label": "보스 체력바", "group": "hud", "visible": True, "x": 360, "y": 52, "width": 560, "height": 48, "bg_color": [18, 10, 12, 225], "border_color": [230, 41, 55, 255], "accent_color": [205, 35, 45, 255]},
                    {"id": "quest_tracker", "label": "현재 퀘스트 트래커", "group": "hud", "visible": True, "x": 1000, "y": 14, "width": 266, "height": 135, "bg_color": [14, 16, 24, 205], "border_color": [130, 118, 92, 200], "accent_color": [255, 203, 0, 255]},
                    {"id": "minimap", "label": "미니맵", "group": "hud", "visible": True, "x": 1100, "y": 158, "width": 166, "height": 126, "bg_color": [10, 12, 18, 210], "border_color": [130, 118, 92, 200], "accent_color": [255, 255, 255, 255], "cell_size": 5},
                    {"id": "action_bar", "label": "하단 스킬 퀵슬롯", "group": "hud", "visible": True, "x": 20, "y": 632, "width": 796, "height": 76, "bg_color": [240, 231, 208, 238], "border_color": [68, 52, 36, 245], "accent_color": [174, 48, 40, 255]},
                    {"id": "item_quick_bar", "label": "하단 우측 소비 아이템 퀵슬롯", "group": "hud", "visible": True, "x": 828, "y": 632, "width": 432, "height": 76, "bg_color": [236, 232, 212, 240], "border_color": [43, 108, 92, 245], "accent_color": [43, 108, 92, 255]},
                    {"id": "toast_area", "label": "알림(Toast) 표시 영역", "group": "hud", "visible": True, "x": 390, "y": 115, "width": 500, "height": 32, "bg_color": [12, 14, 22, 205], "border_color": [130, 118, 92, 180], "accent_color": [255, 203, 0, 255]},
                    {"id": "dialogue_panel", "label": "NPC 대화창", "group": "popup", "visible": True, "x": 290, "y": 480, "width": 700, "height": 165, "bg_color": [14, 16, 26, 240], "border_color": [255, 203, 0, 255], "accent_color": [255, 203, 0, 255]},
                    {"id": "shop_panel", "label": "상점 팝업창", "group": "popup", "visible": True, "x": 310, "y": 110, "width": 660, "height": 500, "bg_color": [14, 16, 26, 244], "border_color": [255, 203, 0, 255], "accent_color": [255, 203, 0, 255]},
                    {"id": "inventory_panel", "label": "인벤토리/장비 팝업창", "group": "popup", "visible": True, "x": 340, "y": 130, "width": 600, "height": 460, "bg_color": [14, 16, 26, 244], "border_color": [102, 191, 255, 255], "accent_color": [102, 191, 255, 255]},
                    {"id": "quest_log_panel", "label": "퀘스트 일지 팝업창", "group": "popup", "visible": True, "x": 330, "y": 140, "width": 620, "height": 440, "bg_color": [14, 16, 26, 244], "border_color": [255, 203, 0, 255], "accent_color": [255, 203, 0, 255]},
                    {"id": "settings_panel", "label": "조작키 설정 팝업창", "group": "popup", "visible": True, "x": 200, "y": 66, "width": 880, "height": 588, "bg_color": [14, 16, 26, 246], "border_color": [130, 195, 255, 255], "accent_color": [255, 203, 0, 255]},
                    {"id": "skill_panel", "label": "스킬북 및 슬롯 장착 팝업창", "group": "popup", "visible": True, "x": 210, "y": 72, "width": 860, "height": 576, "bg_color": [14, 16, 26, 246], "border_color": [130, 205, 255, 255], "accent_color": [255, 203, 0, 255]},
                    {"id": "stats_panel", "label": "캐릭터 스탯 및 성장 팝업창", "group": "popup", "visible": True, "x": 220, "y": 84, "width": 840, "height": 552, "bg_color": [14, 16, 26, 246], "border_color": [255, 203, 0, 255], "accent_color": [255, 203, 0, 255]},
                    {"id": "world_map_panel", "label": "한반도 전체 지도 두루마리", "group": "popup", "visible": True, "x": 70, "y": 42, "width": 1140, "height": 636, "bg_color": [244, 235, 214, 250], "border_color": [68, 52, 36, 255], "accent_color": [174, 46, 38, 255]},
                    {"id": "exit_panel", "label": "게임 종료 및 저장 팝업창", "group": "popup", "visible": True, "x": 380, "y": 175, "width": 520, "height": 370, "bg_color": [14, 16, 26, 248], "border_color": [215, 165, 90, 255], "accent_color": [255, 203, 0, 255]},
                ],
            },
        }

    @staticmethod
    def parse_rgba(val: Any) -> List[int]:
        if isinstance(val, list) and len(val) in (3, 4):
            nums = [max(0, min(255, int(c))) for c in val]
            return nums if len(nums) == 4 else nums + [255]
        if isinstance(val, str):
            s = val.strip()
            if s.startswith("#") and len(s) in (7, 9):
                r = int(s[1:3], 16)
                g = int(s[3:5], 16)
                b = int(s[5:7], 16)
                a = int(s[7:9], 16) if len(s) == 9 else 255
                return [r, g, b, a]
            parts = [int(p.strip()) for p in s.split(",") if p.strip()]
            if len(parts) in (3, 4):
                nums = [max(0, min(255, c)) for c in parts]
                return nums if len(nums) == 4 else nums + [255]
        raise ValueError(f"Invalid RGBA color: {val} (use [R,G,B,A], 'R,G,B,A', or '#RRGGBB')")

    def load_ui_layout(self) -> Dict[str, Any]:
        if not self.ui_layout_path.exists():
            data = self.default_ui_layout()
            self._write_json(self.ui_layout_path, data)
            return data
        return self._read_json(self.ui_layout_path)

    def save_ui_layout(self, data: Dict[str, Any]) -> Dict[str, Any]:
        self._write_json(self.ui_layout_path, data)
        return {"saved": "data/ui_layout.json"}

    def get_string_map(self) -> Dict[str, str]:
        try:
            return dict(self._read_json("data/strings.json").get("strings", {}))
        except Exception:
            return {}

    def get_lobby_layout(self) -> Dict[str, Any]:
        layout = self.load_ui_layout()
        return {
            "reference_width": layout.get("reference_width", 1280),
            "reference_height": layout.get("reference_height", 720),
            "lobby": layout.get("lobby", {}),
        }

    def update_lobby_bg(self, bg_top: Any = None, bg_bottom: Any = None) -> Dict[str, Any]:
        layout = self.load_ui_layout()
        lob = layout.setdefault("lobby", {})
        if bg_top is not None:
            lob["bg_top_color"] = self.parse_rgba(bg_top)
        if bg_bottom is not None:
            lob["bg_bottom_color"] = self.parse_rgba(bg_bottom)
        self.save_ui_layout(layout)
        return {"bg_top_color": lob.get("bg_top_color"), "bg_bottom_color": lob.get("bg_bottom_color")}

    def update_lobby_element(self, elem_id: str, updates: Dict[str, Any]) -> Dict[str, Any]:
        layout = self.load_ui_layout()
        elems = layout.setdefault("lobby", {}).setdefault("elements", [])
        target = next((e for e in elems if e.get("id") == elem_id), None)
        if target is None:
            raise ValueError(f"Lobby element not found: {elem_id}")

        color_fields = {"color", "bg_color", "hover_color", "border_color"}
        int_fields = {"x", "y", "width", "height", "art_id", "frame_w", "frame_h", "font_size"}
        for k, v in updates.items():
            if v is None:
                continue
            if k in color_fields:
                target[k] = self.parse_rgba(v)
            elif k in int_fields:
                target[k] = int(round(float(v)))
            elif k == "visible":
                target[k] = bool(v) if not isinstance(v, str) else v.lower() in ("true", "1", "yes")
            else:
                target[k] = v

        self.save_ui_layout(layout)
        return target

    def add_lobby_element(self, element: Dict[str, Any]) -> Dict[str, Any]:
        if "id" not in element or not str(element["id"]).strip():
            raise ValueError("Lobby element requires a non-empty 'id'")
        elem_type = element.get("type", "text")
        if elem_type not in ("sprite", "text", "guide_card", "button", "panel", "name_input"):
            raise ValueError("Lobby element type must be one of: sprite, text, guide_card, button, panel, name_input")

        layout = self.load_ui_layout()
        elems = layout.setdefault("lobby", {}).setdefault("elements", [])
        if any(e.get("id") == element["id"] for e in elems):
            raise ValueError(f"Duplicate lobby element ID: {element['id']}")

        rec = {
            "id": str(element["id"]).strip(),
            "label": element.get("label", element["id"]),
            "type": elem_type,
            "visible": bool(element.get("visible", True)),
            "x": int(element.get("x", 440)),
            "y": int(element.get("y", 200)),
            "width": int(element.get("width", 400 if elem_type == "text" else 160)),
            "height": int(element.get("height", 40 if elem_type == "text" else 120)),
        }
        for opt in ("action", "art_id", "frame_w", "frame_h", "text_key", "text", "text_keys", "font_size", "align"):
            if opt in element:
                rec[opt] = element[opt]
        for cf in ("color", "bg_color", "hover_color", "border_color"):
            if cf in element:
                rec[cf] = self.parse_rgba(element[cf])
        if elem_type == "text" and "color" not in rec:
            rec["color"] = [255, 255, 255, 255]
            rec.setdefault("font_size", 22)
            rec.setdefault("align", "center")
            rec.setdefault("text", "새 로비 텍스트")
        if elem_type == "sprite":
            rec.setdefault("art_id", 509)
            rec.setdefault("color", [255, 255, 255, 255])
        if elem_type == "panel":
            rec.setdefault("bg_color", [20, 24, 38, 210])
            rec.setdefault("border_color", [160, 140, 95, 200])

        elems.append(rec)
        self.save_ui_layout(layout)
        return rec

    def delete_lobby_element(self, elem_id: str) -> Dict[str, Any]:
        layout = self.load_ui_layout()
        elems = layout.setdefault("lobby", {}).setdefault("elements", [])
        before = len(elems)
        layout["lobby"]["elements"] = [e for e in elems if e.get("id") != elem_id]
        if len(layout["lobby"]["elements"]) == before:
            raise ValueError(f"Lobby element not found: {elem_id}")
        self.save_ui_layout(layout)
        return {"deleted": elem_id}

    def reset_lobby_layout(self) -> Dict[str, Any]:
        layout = self.load_ui_layout()
        layout["lobby"] = self.default_ui_layout()["lobby"]
        self.save_ui_layout(layout)
        return layout["lobby"]

    def get_hud_layout(self) -> Dict[str, Any]:
        layout = self.load_ui_layout()
        return {
            "reference_width": layout.get("reference_width", 1280),
            "reference_height": layout.get("reference_height", 720),
            "widgets": layout.get("hud", {}).get("widgets", []),
        }

    def get_hud_widget(self, widget_id: str) -> Dict[str, Any]:
        for w in self.get_hud_layout()["widgets"]:
            if w.get("id") == widget_id:
                return w
        raise ValueError(f"HUD widget not found: {widget_id}")

    def update_hud_widget(self, widget_id: str, updates: Dict[str, Any]) -> Dict[str, Any]:
        layout = self.load_ui_layout()
        widgets = layout.setdefault("hud", {}).setdefault("widgets", [])
        target = next((w for w in widgets if w.get("id") == widget_id), None)
        if target is None:
            raise ValueError(f"HUD widget not found: {widget_id}")

        color_fields = {"bg_color", "border_color", "accent_color"}
        int_fields = {"x", "y", "width", "height", "cell_size"}
        for k, v in updates.items():
            if v is None:
                continue
            if k in color_fields:
                target[k] = self.parse_rgba(v)
            elif k in int_fields:
                target[k] = int(round(float(v)))
            elif k == "visible":
                target[k] = bool(v) if not isinstance(v, str) else v.lower() in ("true", "1", "yes")
            else:
                target[k] = v

        self.save_ui_layout(layout)
        return target

    def reset_hud_layout(self) -> Dict[str, Any]:
        layout = self.load_ui_layout()
        layout["hud"] = self.default_ui_layout()["hud"]
        self.save_ui_layout(layout)
        return layout["hud"]

    def validate_ui_layout(self) -> Dict[str, Any]:
        issues: List[str] = []
        if not self.ui_layout_path.exists():
            return {"ok": False, "issues": ["[ui_layout.json] Missing file data/ui_layout.json"]}
        layout = self.load_ui_layout()
        rw = int(layout.get("reference_width", 1280))
        rh = int(layout.get("reference_height", 720))
        art_ids = {e["art_id"] for e in self.list_art_mappings() if e["exists"]}
        strings = self.get_string_map()

        for e in layout.get("lobby", {}).get("elements", []):
            eid = e.get("id", "?")
            if e.get("width", 0) <= 0 or e.get("height", 0) <= 0:
                issues.append(f"[ui_layout.json] Lobby '{eid}' has non-positive size")
            if e.get("type") == "sprite" and e.get("art_id") not in art_ids:
                issues.append(f"[ui_layout.json] Lobby '{eid}' references missing art_id {e.get('art_id')}")
            tk_key = e.get("text_key", "")
            if tk_key and tk_key not in strings:
                issues.append(f"[ui_layout.json] Lobby '{eid}' references unknown text_key '{tk_key}'")
            for gtk in e.get("text_keys", []):
                if gtk not in strings:
                    issues.append(f"[ui_layout.json] Lobby '{eid}' references unknown guide text_key '{gtk}'")

        for w in layout.get("hud", {}).get("widgets", []):
            wid = w.get("id", "?")
            if w.get("width", 0) <= 0 or w.get("height", 0) <= 0:
                issues.append(f"[ui_layout.json] HUD widget '{wid}' has non-positive size")
            if w.get("x", 0) < -rw or w.get("x", 0) > rw * 2 or w.get("y", 0) < -rh or w.get("y", 0) > rh * 2:
                issues.append(f"[ui_layout.json] HUD widget '{wid}' position far outside screen")

        return {"ok": len(issues) == 0, "issues": issues}

    # ==================================================================
    # 7. SKILL PIPELINE COMPOSER (data/skills.json)
    # ==================================================================
    @staticmethod
    def list_effect_types() -> List[Dict[str, Any]]:
        out = []
        for etype, spec in SKILL_EFFECT_CATALOG.items():
            out.append({
                "type": etype,
                "label": spec["label"],
                "color": spec["color"],
                "description": spec["description"],
                "child_branch": spec["child_branch"],
                "defaults": copy.deepcopy(spec["defaults"]),
                "fields": [{"name": f[0], "label": f[1], "kind": f[2]} for f in spec["fields"]],
            })
        return out

    def load_skills_data(self) -> Dict[str, Any]:
        if not self.skills_path.exists():
            return {
                "default_equip_slots": 3,
                "max_equip_slots": 10,
                "slot_expand_gold_cost": 100,
                "default_equipped": [],
                "skills": [],
            }
        return self._read_json(self.skills_path)

    def save_skills_data(self, data: Dict[str, Any]) -> Dict[str, Any]:
        self._write_json(self.skills_path, data)
        return {"saved": "data/skills.json", "skill_count": len(data.get("skills", []))}

    def get_skill_config(self) -> Dict[str, Any]:
        d = self.load_skills_data()
        return {
            "default_equip_slots": int(d.get("default_equip_slots", 3)),
            "max_equip_slots": int(d.get("max_equip_slots", 10)),
            "slot_expand_gold_cost": int(d.get("slot_expand_gold_cost", 100)),
            "default_equipped": list(d.get("default_equipped", [])),
            "default_gyeonggong": str(d.get("default_gyeonggong", "")),
        }

    def update_skill_config(
        self,
        default_equip_slots: Optional[int] = None,
        max_equip_slots: Optional[int] = None,
        slot_expand_gold_cost: Optional[int] = None,
        default_equipped: Optional[List[str]] = None,
        default_gyeonggong: Optional[str] = None,
    ) -> Dict[str, Any]:
        d = self.load_skills_data()
        if max_equip_slots is not None:
            mx = int(max_equip_slots)
            if not (1 <= mx <= 10):
                raise ValueError("max_equip_slots must be between 1 and 10")
            d["max_equip_slots"] = mx
        mx_cur = int(d.get("max_equip_slots", 10))
        if default_equip_slots is not None:
            df = int(default_equip_slots)
            if not (1 <= df <= mx_cur):
                raise ValueError(f"default_equip_slots must be between 1 and {mx_cur}")
            d["default_equip_slots"] = df
        if slot_expand_gold_cost is not None:
            d["slot_expand_gold_cost"] = max(0, int(slot_expand_gold_cost))
        skill_map = {s.get("id"): s for s in d.get("skills", [])}
        if default_equipped is not None:
            for sid in default_equipped:
                if sid not in skill_map:
                    raise ValueError(f"Unknown skill ID in default_equipped: '{sid}'")
                if skill_map[sid].get("kind", "active") != "active":
                    raise ValueError(f"default_equipped requires active skill, got '{sid}' ({skill_map[sid].get('kind')})")
            d["default_equipped"] = list(default_equipped)
        if default_gyeonggong is not None:
            gid = default_gyeonggong.strip()
            if gid:
                if gid not in skill_map:
                    raise ValueError(f"Unknown skill ID in default_gyeonggong: '{gid}'")
                if skill_map[gid].get("kind", "active") != "gyeonggong":
                    raise ValueError(f"default_gyeonggong requires kind='gyeonggong', got '{gid}' ({skill_map[gid].get('kind')})")
            d["default_gyeonggong"] = gid
        self.save_skills_data(d)
        return self.get_skill_config()

    @staticmethod
    def summarize_effect_pipeline(effects: List[Dict[str, Any]]) -> str:
        parts = []
        for ef in effects:
            et = ef.get("type", "?")
            sub_parts = []
            if isinstance(ef.get("on_hit"), list) and ef["on_hit"]:
                sub_parts.append(f"on_hit({DesignerCore.summarize_effect_pipeline(ef['on_hit'])})")
            if isinstance(ef.get("on_explode"), list) and ef["on_explode"]:
                sub_parts.append(f"on_explode({DesignerCore.summarize_effect_pipeline(ef['on_explode'])})")
            if sub_parts:
                parts.append(f"{et} -> {' & '.join(sub_parts)}")
            else:
                parts.append(et)
        return " + ".join(parts) if parts else "(효과 없음)"

    @staticmethod
    def count_pipeline_nodes(effects: List[Dict[str, Any]]) -> int:
        total = 0
        for ef in effects:
            total += 1
            if isinstance(ef.get("on_hit"), list):
                total += DesignerCore.count_pipeline_nodes(ef["on_hit"])
            if isinstance(ef.get("on_explode"), list):
                total += DesignerCore.count_pipeline_nodes(ef["on_explode"])
        return total

    @staticmethod
    def normalize_skill_costs(costs: Optional[List[Dict[str, Any]]]) -> List[Dict[str, Any]]:
        if not costs:
            return []
        if not isinstance(costs, list):
            raise ValueError("costs must be a JSON array of {'type': ..., 'amount': ...}")
        out: List[Dict[str, Any]] = []
        valid_costs = set(SKILL_COST_TYPES)
        for entry in costs:
            if not isinstance(entry, dict):
                raise ValueError("Each cost entry must be an object {'type': ..., 'amount': ...}")
            ct = str(entry.get("type", "none")).strip()
            if ct not in valid_costs:
                raise ValueError(f"Invalid cost type '{ct}'. Valid: {SKILL_COST_TYPES}")
            if ct == "none":
                continue
            amt = float(entry.get("amount", 0))
            if ct == "cast":
                amt = round(max(0.05, min(15.0, amt)), 2)
            else:
                amt = max(0, int(round(amt)))
                if amt <= 0:
                    continue
            out.append({"type": ct, "amount": amt})
        return out

    @classmethod
    def get_effective_skill_costs(cls, sk: Dict[str, Any]) -> List[Dict[str, Any]]:
        raw = sk.get("costs")
        if isinstance(raw, list) and raw:
            return cls.normalize_skill_costs(raw)
        out: List[Dict[str, Any]] = []
        ct = str(sk.get("cost_type", "none")).strip()
        amt = int(sk.get("cost_amount", 0))
        if ct in ("mp", "energy", "hp") and amt > 0:
            out.append({"type": ct, "amount": amt})
        cast_t = float(sk.get("cast_time", 0.0))
        if cast_t <= 0.0 and ct == "cast":
            cast_t = float(amt) if amt > 0 else 1.5
        if cast_t > 0.0:
            out.append({"type": "cast", "amount": round(cast_t, 2)})
        return out

    @classmethod
    def format_skill_costs_summary(cls, sk: Dict[str, Any]) -> str:
        eff = cls.get_effective_skill_costs(sk)
        if not eff:
            return "none:0"
        parts = []
        for c in eff:
            if c["type"] == "cast":
                parts.append(f"cast:{c['amount']}s")
            else:
                parts.append(f"{c['type']}:{c['amount']}")
        return " + ".join(parts)

    @classmethod
    def _sync_legacy_cost_fields(cls, sk: Dict[str, Any], norm_costs: List[Dict[str, Any]]) -> None:
        sk["costs"] = norm_costs
        primary_res = next((c for c in norm_costs if c["type"] in ("mp", "energy", "hp")), None)
        total_cast = round(sum(float(c["amount"]) for c in norm_costs if c["type"] == "cast"), 2)
        if primary_res:
            sk["cost_type"] = primary_res["type"]
            sk["cost_amount"] = int(primary_res["amount"])
        elif total_cast > 0.0:
            sk["cost_type"] = "cast"
            sk["cost_amount"] = 0
        else:
            sk["cost_type"] = "none"
            sk["cost_amount"] = 0
        if total_cast > 0.0:
            sk["cast_time"] = total_cast
        else:
            sk.pop("cast_time", None)

    def list_skills(self) -> List[Dict[str, Any]]:
        d = self.load_skills_data()
        out = []
        for s in d.get("skills", []):
            efs = s.get("effects", [])
            eff_costs = self.get_effective_skill_costs(s)
            out.append({
                "id": s.get("id", ""),
                "name": s.get("name", ""),
                "school": s.get("school", "martial"),
                "kind": s.get("kind", "active"),
                "passive_trigger": s.get("passive_trigger", "none"),
                "cost_type": s.get("cost_type", "none"),
                "cost_amount": int(s.get("cost_amount", 0)),
                "costs": eff_costs,
                "cost_summary": self.format_skill_costs_summary(s),
                "cast_time": float(s.get("cast_time", 0.0)),
                "cooldown": float(s.get("cooldown", 3.0)),
                "unlock_level": int(s.get("unlock_level", 1)),
                "icon_art_id": int(s.get("icon_art_id", 602)),
                "cast_glyph": str(s.get("cast_glyph", "")),
                "node_count": self.count_pipeline_nodes(efs),
                "pipeline": self.summarize_effect_pipeline(efs),
            })
        return out

    def get_skill(self, skill_id: str) -> Dict[str, Any]:
        d = self.load_skills_data()
        for s in d.get("skills", []):
            if s.get("id") == skill_id:
                return s
        raise ValueError(f"Skill not found: '{skill_id}'")

    def create_skill(
        self,
        skill_id: str,
        name: str,
        description: str = "",
        icon_art_id: int = 602,
        cost_type: str = "mp",
        cost_amount: int = 20,
        cooldown: float = 4.0,
        unlock_level: int = 1,
        effects: Optional[List[Dict[str, Any]]] = None,
        school: str = "martial",
        kind: str = "active",
        passive_trigger: str = "none",
        passive_threshold: float = 0.35,
        passive_bonus_stats: Optional[Dict[str, float]] = None,
        cast_glyph: str = "",
        cast_halo_color: Optional[List[int]] = None,
        cast_glyph_color: Optional[List[int]] = None,
        cast_halo_duration: Optional[float] = None,
        costs: Optional[List[Dict[str, Any]]] = None,
        cast_time: Optional[float] = None,
        cast_anim: Optional[str] = None,
        cast_fx_style: Optional[str] = None,
    ) -> Dict[str, Any]:
        sid = skill_id.strip()
        if not re.match(r"^[a-zA-Z0-9_\-]+$", sid):
            raise ValueError("skill_id must contain only ASCII letters, digits, '_' or '-'")
        if cost_type not in SKILL_COST_TYPES:
            raise ValueError(f"Invalid cost_type '{cost_type}'. Valid: {SKILL_COST_TYPES}")
        if school not in SKILL_SCHOOLS:
            raise ValueError(f"Invalid school '{school}'. Valid: {SKILL_SCHOOLS}")
        if kind not in SKILL_KINDS:
            raise ValueError(f"Invalid kind '{kind}'. Valid: {SKILL_KINDS}")
        if passive_trigger not in PASSIVE_TRIGGERS:
            raise ValueError(f"Invalid passive_trigger '{passive_trigger}'. Valid: {PASSIVE_TRIGGERS}")
        d = self.load_skills_data()
        skills = d.setdefault("skills", [])
        if any(s.get("id") == sid for s in skills):
            raise ValueError(f"Duplicate skill ID: '{sid}'")

        rec: Dict[str, Any] = {
            "id": sid,
            "name": name.strip() or sid,
            "school": school,
            "kind": kind,
            "passive_trigger": passive_trigger if kind == "passive" else "none",
            "description": description.strip(),
            "icon_art_id": int(icon_art_id),
            "cost_type": "none" if kind == "passive" else cost_type,
            "cost_amount": 0 if kind == "passive" else max(0, int(cost_amount)),
            "cooldown": max(0.0, float(cooldown)) if kind == "passive" else max(0.1, float(cooldown)),
            "unlock_level": max(1, int(unlock_level)),
            "effects": copy.deepcopy(effects) if effects is not None else [],
        }
        if kind != "passive":
            if costs is not None:
                norm_costs = self.normalize_skill_costs(costs)
                self._sync_legacy_cost_fields(rec, norm_costs)
            elif cast_time is not None and float(cast_time) > 0.0:
                rec["cast_time"] = round(max(0.05, min(15.0, float(cast_time))), 2)
                self._sync_legacy_cost_fields(rec, self.get_effective_skill_costs(rec))
        if cast_anim:
            rec["cast_anim"] = str(cast_anim).strip()
        if cast_fx_style:
            rec["cast_fx_style"] = str(cast_fx_style).strip()
        if kind == "passive" and passive_trigger == "on_low_hp":
            rec["passive_threshold"] = max(0.05, min(0.95, float(passive_threshold)))
        if passive_bonus_stats:
            rec["passive_bonus_stats"] = {str(k): float(v) for k, v in passive_bonus_stats.items()}
        if cast_glyph and str(cast_glyph).strip():
            rec["cast_glyph"] = str(cast_glyph).strip()
        if cast_halo_color is not None:
            rec["cast_halo_color"] = [max(0, min(255, int(c))) for c in cast_halo_color[:4]]
        if cast_glyph_color is not None:
            rec["cast_glyph_color"] = [max(0, min(255, int(c))) for c in cast_glyph_color[:4]]
        if cast_halo_duration is not None:
            rec["cast_halo_duration"] = max(0.15, min(4.0, float(cast_halo_duration)))
        skills.append(rec)
        self.save_skills_data(d)
        return rec

    def duplicate_skill(self, source_id: str, new_id: str, new_name: Optional[str] = None) -> Dict[str, Any]:
        src = copy.deepcopy(self.get_skill(source_id))
        sid = new_id.strip()
        if not re.match(r"^[a-zA-Z0-9_\-]+$", sid):
            raise ValueError("new_id must contain only ASCII letters, digits, '_' or '-'")
        d = self.load_skills_data()
        if any(s.get("id") == sid for s in d.get("skills", [])):
            raise ValueError(f"Duplicate skill ID: '{sid}'")
        src["id"] = sid
        src["name"] = (new_name.strip() if new_name else f"{src.get('name', source_id)} (복사)")
        d.setdefault("skills", []).append(src)
        self.save_skills_data(d)
        return src

    def update_skill_meta(self, skill_id: str, updates: Dict[str, Any]) -> Dict[str, Any]:
        d = self.load_skills_data()
        sk = next((s for s in d.get("skills", []) if s.get("id") == skill_id), None)
        if sk is None:
            raise ValueError(f"Skill not found: '{skill_id}'")
        if "name" in updates and updates["name"] is not None:
            sk["name"] = str(updates["name"]).strip()
        if "description" in updates and updates["description"] is not None:
            sk["description"] = str(updates["description"]).strip()
        if "school" in updates and updates["school"] is not None:
            sc = str(updates["school"]).strip()
            if sc not in SKILL_SCHOOLS:
                raise ValueError(f"Invalid school '{sc}'. Valid: {SKILL_SCHOOLS}")
            sk["school"] = sc
        if "kind" in updates and updates["kind"] is not None:
            kd = str(updates["kind"]).strip()
            if kd not in SKILL_KINDS:
                raise ValueError(f"Invalid kind '{kd}'. Valid: {SKILL_KINDS}")
            sk["kind"] = kd
        if "passive_trigger" in updates and updates["passive_trigger"] is not None:
            pt = str(updates["passive_trigger"]).strip()
            if pt not in PASSIVE_TRIGGERS:
                raise ValueError(f"Invalid passive_trigger '{pt}'. Valid: {PASSIVE_TRIGGERS}")
            sk["passive_trigger"] = pt
        if "passive_threshold" in updates and updates["passive_threshold"] is not None:
            sk["passive_threshold"] = max(0.05, min(0.95, float(updates["passive_threshold"])))
        if "passive_bonus_stats" in updates and updates["passive_bonus_stats"] is not None:
            sk["passive_bonus_stats"] = {str(k): float(v) for k, v in updates["passive_bonus_stats"].items()}
        if "icon_art_id" in updates and updates["icon_art_id"] is not None:
            sk["icon_art_id"] = int(updates["icon_art_id"])
        if "costs" in updates and updates["costs"] is not None:
            norm_costs = self.normalize_skill_costs(updates["costs"])
            self._sync_legacy_cost_fields(sk, norm_costs)
        else:
            if "cost_type" in updates and updates["cost_type"] is not None:
                ct = str(updates["cost_type"]).strip()
                if ct not in SKILL_COST_TYPES:
                    raise ValueError(f"Invalid cost_type '{ct}'. Valid: {SKILL_COST_TYPES}")
                sk["cost_type"] = ct
            if "cost_amount" in updates and updates["cost_amount"] is not None:
                sk["cost_amount"] = max(0, int(updates["cost_amount"]))
            if "cast_time" in updates and updates["cast_time"] is not None:
                ct_sec = float(updates["cast_time"])
                if ct_sec > 0.0:
                    sk["cast_time"] = round(min(15.0, ct_sec), 2)
                else:
                    sk.pop("cast_time", None)
            if any(k in updates and updates[k] is not None for k in ("cost_type", "cost_amount", "cast_time")) and "costs" in sk:
                sk.pop("costs", None)
                self._sync_legacy_cost_fields(sk, self.get_effective_skill_costs(sk))
        if "cast_anim" in updates and updates["cast_anim"] is not None:
            ca = str(updates["cast_anim"]).strip()
            if ca:
                sk["cast_anim"] = ca
            else:
                sk.pop("cast_anim", None)
        if "cast_fx_style" in updates and updates["cast_fx_style"] is not None:
            cfs = str(updates["cast_fx_style"]).strip()
            if cfs:
                sk["cast_fx_style"] = cfs
            else:
                sk.pop("cast_fx_style", None)
        if "cooldown" in updates and updates["cooldown"] is not None:
            sk["cooldown"] = max(0.0, float(updates["cooldown"]))
        if "unlock_level" in updates and updates["unlock_level"] is not None:
            sk["unlock_level"] = max(1, int(updates["unlock_level"]))
        if "cast_glyph" in updates and updates["cast_glyph"] is not None:
            cg = str(updates["cast_glyph"]).strip()
            if cg:
                sk["cast_glyph"] = cg
            else:
                sk.pop("cast_glyph", None)
        if "cast_halo_color" in updates and updates["cast_halo_color"] is not None:
            sk["cast_halo_color"] = [max(0, min(255, int(c))) for c in updates["cast_halo_color"][:4]]
        if "cast_glyph_color" in updates and updates["cast_glyph_color"] is not None:
            sk["cast_glyph_color"] = [max(0, min(255, int(c))) for c in updates["cast_glyph_color"][:4]]
        if "cast_halo_duration" in updates and updates["cast_halo_duration"] is not None:
            sk["cast_halo_duration"] = max(0.15, min(4.0, float(updates["cast_halo_duration"])))
        self.save_skills_data(d)
        return sk

    def delete_skill(self, skill_id: str) -> Dict[str, Any]:
        d = self.load_skills_data()
        before = len(d.get("skills", []))
        d["skills"] = [s for s in d.get("skills", []) if s.get("id") != skill_id]
        if len(d["skills"]) == before:
            raise ValueError(f"Skill not found: '{skill_id}'")
        d["default_equipped"] = [sid for sid in d.get("default_equipped", []) if sid != skill_id]
        self.save_skills_data(d)
        return {"deleted": skill_id}

    @staticmethod
    def _resolve_effect_list_and_index(
        skill: Dict[str, Any], node_path: str
    ) -> Tuple[List[Dict[str, Any]], int]:
        """Resolves path like '0', '0.on_hit.1', '0.on_hit.0.on_explode.2' -> (parent_list, index)."""
        tokens = [t.strip() for t in str(node_path).split(".") if t.strip()]
        if not tokens:
            raise ValueError("Empty effect node_path")
        cur_list = skill.setdefault("effects", [])
        i = 0
        while i < len(tokens):
            try:
                idx = int(tokens[i])
            except ValueError:
                raise ValueError(f"Invalid index '{tokens[i]}' in node_path '{node_path}'")
            if idx < 0 or idx >= len(cur_list):
                raise ValueError(f"Effect index {idx} out of range in '{node_path}'")
            if i == len(tokens) - 1:
                return cur_list, idx
            if i + 1 >= len(tokens):
                raise ValueError(f"Incomplete node_path '{node_path}'")
            branch = tokens[i + 1]
            if branch not in ("on_hit", "on_explode"):
                raise ValueError(f"Invalid branch '{branch}' in node_path '{node_path}' (use on_hit or on_explode)")
            cur_list = cur_list[idx].setdefault(branch, [])
            i += 2
        raise ValueError(f"Malformed node_path '{node_path}'")

    @classmethod
    def _coerce_effect_params(cls, effect_type: str, params: Dict[str, Any]) -> Dict[str, Any]:
        spec = SKILL_EFFECT_CATALOG.get(effect_type)
        field_kinds = {f[0]: f[2] for f in spec["fields"]} if spec else {}
        out: Dict[str, Any] = {}
        for k, v in params.items():
            if v is None or k == "type":
                continue
            kind = field_kinds.get(k)
            if kind == "int":
                out[k] = int(round(float(v)))
            elif kind == "float":
                out[k] = float(v)
            elif kind == "bool":
                out[k] = bool(v) if not isinstance(v, str) else v.strip().lower() in ("true", "1", "yes")
            elif kind == "rgba":
                out[k] = cls.parse_rgba(v)
            else:
                out[k] = v
        return out

    def add_skill_effect(
        self,
        skill_id: str,
        effect_type: str,
        params: Optional[Dict[str, Any]] = None,
        parent_path: Optional[str] = None,
        branch: Optional[str] = None,
        index: Optional[int] = None,
    ) -> Dict[str, Any]:
        if effect_type not in SKILL_EFFECT_CATALOG:
            raise ValueError(f"Unknown effect_type '{effect_type}'. Valid: {list(SKILL_EFFECT_CATALOG.keys())}")
        d = self.load_skills_data()
        sk = next((s for s in d.get("skills", []) if s.get("id") == skill_id), None)
        if sk is None:
            raise ValueError(f"Skill not found: '{skill_id}'")

        node = copy.deepcopy(SKILL_EFFECT_CATALOG[effect_type]["defaults"])
        if params:
            node.update(self._coerce_effect_params(effect_type, params))

        if parent_path:
            plist, pidx = self._resolve_effect_list_and_index(sk, parent_path)
            parent_node = plist[pidx]
            ptype = parent_node.get("type", "")
            expected_branch = SKILL_EFFECT_CATALOG.get(ptype, {}).get("child_branch")
            chosen_branch = branch or expected_branch
            if chosen_branch not in ("on_hit", "on_explode"):
                raise ValueError(
                    f"Parent effect '{ptype}' at '{parent_path}' does not support nested child effects "
                    "(only spawn_projectile -> on_hit and spawn_zone -> on_explode)"
                )
            target_list = parent_node.setdefault(chosen_branch, [])
            prefix = f"{parent_path}.{chosen_branch}."
        else:
            target_list = sk.setdefault("effects", [])
            prefix = ""

        if index is None or index < 0 or index >= len(target_list):
            target_list.append(node)
            new_idx = len(target_list) - 1
        else:
            target_list.insert(int(index), node)
            new_idx = int(index)

        self.save_skills_data(d)
        return {
            "skill_id": skill_id,
            "node_path": f"{prefix}{new_idx}",
            "effect": node,
            "pipeline": self.summarize_effect_pipeline(sk["effects"]),
        }

    def update_skill_effect(self, skill_id: str, node_path: str, updates: Dict[str, Any]) -> Dict[str, Any]:
        d = self.load_skills_data()
        sk = next((s for s in d.get("skills", []) if s.get("id") == skill_id), None)
        if sk is None:
            raise ValueError(f"Skill not found: '{skill_id}'")
        plist, idx = self._resolve_effect_list_and_index(sk, node_path)
        node = plist[idx]
        if "type" in updates and updates["type"] and updates["type"] != node.get("type"):
            new_type = str(updates["type"])
            if new_type not in SKILL_EFFECT_CATALOG:
                raise ValueError(f"Unknown effect_type '{new_type}'")
            preserved_hit = node.get("on_hit")
            preserved_exp = node.get("on_explode")
            node.clear()
            node.update(copy.deepcopy(SKILL_EFFECT_CATALOG[new_type]["defaults"]))
            if new_type == "spawn_projectile" and isinstance(preserved_hit, list):
                node["on_hit"] = preserved_hit
            if new_type == "spawn_zone" and isinstance(preserved_exp, list):
                node["on_explode"] = preserved_exp
        coerced = self._coerce_effect_params(node.get("type", ""), updates)
        node.update(coerced)
        self.save_skills_data(d)
        return {"skill_id": skill_id, "node_path": node_path, "effect": node}

    def remove_skill_effect(self, skill_id: str, node_path: str) -> Dict[str, Any]:
        d = self.load_skills_data()
        sk = next((s for s in d.get("skills", []) if s.get("id") == skill_id), None)
        if sk is None:
            raise ValueError(f"Skill not found: '{skill_id}'")
        plist, idx = self._resolve_effect_list_and_index(sk, node_path)
        removed = plist.pop(idx)
        self.save_skills_data(d)
        return {
            "skill_id": skill_id,
            "removed_path": node_path,
            "removed_type": removed.get("type"),
            "pipeline": self.summarize_effect_pipeline(sk["effects"]),
        }

    def move_skill_effect(self, skill_id: str, node_path: str, direction: str) -> Dict[str, Any]:
        if direction not in ("up", "down"):
            raise ValueError("direction must be 'up' or 'down'")
        d = self.load_skills_data()
        sk = next((s for s in d.get("skills", []) if s.get("id") == skill_id), None)
        if sk is None:
            raise ValueError(f"Skill not found: '{skill_id}'")
        plist, idx = self._resolve_effect_list_and_index(sk, node_path)
        new_idx = idx - 1 if direction == "up" else idx + 1
        if new_idx < 0 or new_idx >= len(plist):
            return {"skill_id": skill_id, "node_path": node_path, "moved": False}
        plist[idx], plist[new_idx] = plist[new_idx], plist[idx]
        tokens = [t.strip() for t in str(node_path).split(".") if t.strip()]
        tokens[-1] = str(new_idx)
        new_path = ".".join(tokens)
        self.save_skills_data(d)
        return {"skill_id": skill_id, "node_path": new_path, "moved": True}

    def validate_skills(self) -> Dict[str, Any]:
        issues: List[str] = []
        if not self.skills_path.exists():
            return {"ok": False, "issues": ["[skills.json] Missing file data/skills.json"]}
        sdata = self._read_json(self.skills_path)
        art_ids = {e["art_id"] for e in self.list_art_mappings() if e["exists"]}

        def_slots = int(sdata.get("default_equip_slots", 3))
        max_slots = int(sdata.get("max_equip_slots", 10))
        if not (1 <= def_slots <= max_slots <= 10):
            issues.append(f"[skills.json] Invalid slot bounds: default={def_slots}, max={max_slots}")

        valid_effects = set(SKILL_EFFECT_CATALOG.keys())
        valid_costs = set(SKILL_COST_TYPES)
        valid_schools = set(SKILL_SCHOOLS)
        valid_kinds = set(SKILL_KINDS)
        valid_triggers = set(PASSIVE_TRIGGERS)
        chant_ids: set[str] = set()
        chants_path = self.data_dir / "dosul_chants.json"
        if chants_path.exists():
            try:
                cdata = self._read_json(chants_path)
                for ch in cdata.get("chants", []):
                    if isinstance(ch, dict) and ch.get("id"):
                        chant_ids.add(str(ch["id"]))
            except Exception as exc:
                issues.append(f"[dosul_chants.json] Failed to parse: {exc}")

        def _check_effects(sid: str, ef_list: List[Dict[str, Any]]) -> None:
            for ef in ef_list:
                et = ef.get("type", "")
                if et not in valid_effects:
                    issues.append(f"[skills.json] Skill '{sid}' uses unknown effect type '{et}'")
                if "art_id" in ef and ef["art_id"] not in art_ids:
                    issues.append(f"[skills.json] Skill '{sid}' effect '{et}' references missing art_id {ef['art_id']}")
                if isinstance(ef.get("on_hit"), list):
                    _check_effects(sid, ef["on_hit"])
                if isinstance(ef.get("on_explode"), list):
                    _check_effects(sid, ef["on_explode"])

        skill_map: Dict[str, Dict[str, Any]] = {}
        for sk in sdata.get("skills", []):
            sid = sk.get("id", "")
            skill_map[sid] = sk
            if sk.get("icon_art_id") not in art_ids:
                issues.append(f"[skills.json] Skill '{sid}' references missing icon_art_id {sk.get('icon_art_id')}")
            if sk.get("cost_type", "none") not in valid_costs:
                issues.append(f"[skills.json] Skill '{sid}' invalid cost_type '{sk.get('cost_type')}'")
            if "costs" in sk:
                if not isinstance(sk["costs"], list):
                    issues.append(f"[skills.json] Skill '{sid}' costs must be a list")
                else:
                    for ci, ce in enumerate(sk["costs"]):
                        if not isinstance(ce, dict):
                            issues.append(f"[skills.json] Skill '{sid}' costs[{ci}] must be an object")
                            continue
                        cet = ce.get("type", "")
                        if cet not in valid_costs:
                            issues.append(f"[skills.json] Skill '{sid}' costs[{ci}] invalid type '{cet}'")
                        try:
                            if float(ce.get("amount", 0)) < 0:
                                issues.append(f"[skills.json] Skill '{sid}' costs[{ci}] negative amount")
                        except (TypeError, ValueError):
                            issues.append(f"[skills.json] Skill '{sid}' costs[{ci}] non-numeric amount")
            if sk.get("school", "martial") not in valid_schools:
                issues.append(f"[skills.json] Skill '{sid}' invalid school '{sk.get('school')}'")
            if sk.get("kind", "active") not in valid_kinds:
                issues.append(f"[skills.json] Skill '{sid}' invalid kind '{sk.get('kind')}'")
            if sk.get("passive_trigger", "none") not in valid_triggers:
                issues.append(f"[skills.json] Skill '{sid}' invalid passive_trigger '{sk.get('passive_trigger')}'")
            cid = str(sk.get("cast_chant_id", "")).strip()
            if cid and chant_ids and cid not in chant_ids:
                issues.append(f"[skills.json] Skill '{sid}' references unknown cast_chant_id '{cid}' in data/dosul_chants.json")
            _check_effects(sid, sk.get("effects", []))
        for dsid in sdata.get("default_equipped", []):
            if dsid not in skill_map:
                issues.append(f"[skills.json] default_equipped references unknown skill '{dsid}'")
            elif skill_map[dsid].get("kind", "active") != "active":
                issues.append(f"[skills.json] default_equipped cannot include non-active skill '{dsid}'")
        dgy = str(sdata.get("default_gyeonggong", "")).strip()
        if dgy:
            if dgy not in skill_map:
                issues.append(f"[skills.json] default_gyeonggong references unknown skill '{dgy}'")
            elif skill_map[dgy].get("kind", "active") != "gyeonggong":
                issues.append(f"[skills.json] default_gyeonggong '{dgy}' must have kind 'gyeonggong'")

        return {"ok": len(issues) == 0, "issues": issues}

    # ==================================================================
    # 8. ROLE-SCOPED MARKDOWN DOCS EDITOR (docs/designer, docs/art, docs/code)
    # ==================================================================
    @staticmethod
    def normalize_doc_role(role: str) -> str:
        key = str(role or "").strip().lower()
        if key not in DOC_ROLE_ALIASES:
            raise ValueError(f"Unknown docs role '{role}'. Valid roles: designer, art, code (alias: coder)")
        return DOC_ROLE_ALIASES[key]

    def _resolve_role_doc_path(self, role: str, filename: str) -> Tuple[str, Path]:
        norm_role = self.normalize_doc_role(role)
        fname = str(filename or "").strip()
        if not fname:
            raise ValueError("Document filename is required (e.g. 'game_design.md')")
        if "/" in fname or "\\" in fname or ".." in fname or Path(fname).is_absolute():
            raise PermissionError(
                f"Access denied: '{filename}' must be a plain .md filename inside docs/{norm_role}/ "
                "(cross-role or parent directory paths are forbidden)."
            )
        if not fname.lower().endswith(".md"):
            fname += ".md"
        role_dir = (self.docs_dir / DOC_ROLE_DIRS[norm_role]).resolve()
        role_dir.mkdir(parents=True, exist_ok=True)
        target = (role_dir / fname).resolve()
        if target.parent != role_dir:
            raise PermissionError(f"Access denied: target escapes docs/{norm_role}/")
        return norm_role, target

    def list_role_docs(self, role: str = "all") -> List[Dict[str, Any]]:
        roles = list(DOC_ROLE_DIRS.keys()) if str(role).strip().lower() == "all" else [self.normalize_doc_role(role)]
        out: List[Dict[str, Any]] = []
        for r in roles:
            rdir = self.docs_dir / DOC_ROLE_DIRS[r]
            if not rdir.exists():
                continue
            for p in sorted(rdir.glob("*.md")):
                text = p.read_text(encoding="utf-8")
                lines = text.splitlines()
                title = next((ln.lstrip("#").strip() for ln in lines if ln.strip().startswith("#")), p.stem)
                out.append({
                    "role": r,
                    "file": p.name,
                    "path": p.relative_to(self.root).as_posix(),
                    "title": title,
                    "lines": len(lines),
                    "bytes": len(text.encode("utf-8")),
                })
        return out

    def read_role_doc(
        self,
        role: str,
        filename: str,
        start_line: Optional[int] = None,
        end_line: Optional[int] = None,
    ) -> Dict[str, Any]:
        norm_role, target = self._resolve_role_doc_path(role, filename)
        if not target.exists():
            raise FileNotFoundError(f"Document not found in docs/{norm_role}/: {target.name}")
        text = target.read_text(encoding="utf-8")
        lines = text.splitlines()
        total = len(lines)
        s = max(1, int(start_line)) if start_line is not None else 1
        e = min(total, int(end_line)) if end_line is not None else total
        sliced = "\n".join(lines[s - 1 : e]) if total > 0 and s <= e else ""
        return {
            "role": norm_role,
            "file": target.name,
            "path": target.relative_to(self.root).as_posix(),
            "start_line": s,
            "end_line": e,
            "total_lines": total,
            "content": sliced,
        }

    def write_role_doc(self, role: str, filename: str, content: str, create: bool = False) -> Dict[str, Any]:
        norm_role, target = self._resolve_role_doc_path(role, filename)
        existed = target.exists()
        if not existed and not create:
            raise FileNotFoundError(
                f"Document not found in docs/{norm_role}/: {target.name}. Pass --create to create a new file."
            )
        normalized = content.replace("\r\n", "\n")
        if normalized and not normalized.endswith("\n"):
            normalized += "\n"
        target.write_text(normalized, encoding="utf-8", newline="\n")
        return {
            "role": norm_role,
            "file": target.name,
            "path": target.relative_to(self.root).as_posix(),
            "lines": len(normalized.splitlines()),
            "bytes": len(normalized.encode("utf-8")),
            "created": not existed,
        }

    def replace_in_role_doc(
        self,
        role: str,
        filename: str,
        target_text: str,
        replacement: str,
        replace_all: bool = False,
    ) -> Dict[str, Any]:
        norm_role, target = self._resolve_role_doc_path(role, filename)
        if not target.exists():
            raise FileNotFoundError(f"Document not found in docs/{norm_role}/: {target.name}")
        if not target_text:
            raise ValueError("target text must not be empty")
        text = target.read_text(encoding="utf-8").replace("\r\n", "\n")
        needle = target_text.replace("\r\n", "\n")
        repl = replacement.replace("\r\n", "\n")
        count = text.count(needle)
        if count == 0:
            raise ValueError(f"Target text not found in docs/{norm_role}/{target.name}")
        replaced = count if replace_all else 1
        new_text = text.replace(needle, repl) if replace_all else text.replace(needle, repl, 1)
        if new_text and not new_text.endswith("\n"):
            new_text += "\n"
        target.write_text(new_text, encoding="utf-8", newline="\n")
        return {
            "role": norm_role,
            "file": target.name,
            "path": target.relative_to(self.root).as_posix(),
            "occurrences_found": count,
            "occurrences_replaced": replaced,
            "lines": len(new_text.splitlines()),
        }

    def set_role_doc_section(self, role: str, filename: str, heading: str, body: str) -> Dict[str, Any]:
        norm_role, target = self._resolve_role_doc_path(role, filename)
        if not target.exists():
            raise FileNotFoundError(f"Document not found in docs/{norm_role}/: {target.name}")
        h_raw = heading.strip()
        if not h_raw:
            raise ValueError("heading must not be empty")
        m_req = re.match(r"^(#{1,6})\s+(.+)$", h_raw)
        req_level = len(m_req.group(1)) if m_req else None
        req_title = m_req.group(2).strip() if m_req else h_raw

        lines = target.read_text(encoding="utf-8").replace("\r\n", "\n").splitlines()
        found_idx = -1
        found_level = 0
        for idx, ln in enumerate(lines):
            mh = re.match(r"^(#{1,6})\s+(.+)$", ln.strip())
            if not mh:
                continue
            lvl = len(mh.group(1))
            ttl = mh.group(2).strip()
            if ttl == req_title and (req_level is None or lvl == req_level):
                found_idx = idx
                found_level = lvl
                break

        body_lines = body.replace("\r\n", "\n").rstrip("\n").splitlines()
        if found_idx >= 0:
            end_idx = len(lines)
            for j in range(found_idx + 1, len(lines)):
                mh = re.match(r"^(#{1,6})\s+(.+)$", lines[j].strip())
                if mh and len(mh.group(1)) <= found_level:
                    end_idx = j
                    break
            new_lines = lines[: found_idx + 1] + body_lines + ([""] if end_idx < len(lines) else []) + lines[end_idx:]
            action = "updated"
        else:
            hdr_line = h_raw if m_req else f"## {req_title}"
            new_lines = lines + ([""] if lines and lines[-1].strip() else []) + [hdr_line] + body_lines
            action = "appended"

        new_text = "\n".join(new_lines).rstrip("\n") + "\n"
        target.write_text(new_text, encoding="utf-8", newline="\n")
        return {
            "role": norm_role,
            "file": target.name,
            "path": target.relative_to(self.root).as_posix(),
            "heading": req_title,
            "action": action,
            "lines": len(new_text.splitlines()),
        }

    def append_to_role_doc(self, role: str, filename: str, content: str) -> Dict[str, Any]:
        norm_role, target = self._resolve_role_doc_path(role, filename)
        if not target.exists():
            raise FileNotFoundError(f"Document not found in docs/{norm_role}/: {target.name}")
        existing = target.read_text(encoding="utf-8").replace("\r\n", "\n")
        addition = content.replace("\r\n", "\n")
        if existing and not existing.endswith("\n"):
            existing += "\n"
        new_text = existing + addition
        if new_text and not new_text.endswith("\n"):
            new_text += "\n"
        target.write_text(new_text, encoding="utf-8", newline="\n")
        return {
            "role": norm_role,
            "file": target.name,
            "path": target.relative_to(self.root).as_posix(),
            "lines": len(new_text.splitlines()),
        }

    def delete_role_doc(self, role: str, filename: str) -> Dict[str, Any]:
        norm_role, target = self._resolve_role_doc_path(role, filename)
        if not target.exists():
            raise FileNotFoundError(f"Document not found in docs/{norm_role}/: {target.name}")
        rel = target.relative_to(self.root).as_posix()
        target.unlink()
        return {"role": norm_role, "file": target.name, "deleted": rel}

    # ==================================================================
    # 9. ART STAGING & REVIEW WORKFLOW (art_staging/)
    # ==================================================================
    @staticmethod
    def _sanitize_stage_token(raw: str, label: str = "id") -> str:
        tok = (raw or "").strip()
        if not tok:
            raise ValueError(f"{label} must not be empty")
        if "/" in tok or "\\" in tok or ".." in tok:
            raise ValueError(f"Invalid {label} '{raw}': path separators and '..' are forbidden")
        cleaned = re.sub(r"[^a-zA-Z0-9_\-]", "_", tok)
        if not cleaned:
            raise ValueError(f"Invalid {label} '{raw}'")
        return cleaned

    def _stage_session_dir(self, session_id: str) -> Path:
        sid = self._sanitize_stage_token(session_id, "session_id")
        base = self.staging_dir.resolve()
        target = (base / sid).resolve()
        try:
            target.relative_to(base)
        except ValueError as exc:
            raise ValueError(f"Session path escapes art_staging/: {session_id}") from exc
        return target

    def _load_stage_manifest(self, session_id: str) -> Tuple[Path, Dict[str, Any]]:
        sdir = self._stage_session_dir(session_id)
        mpath = sdir / "manifest.json"
        if not mpath.exists():
            raise FileNotFoundError(f"Art staging session not found: '{session_id}'")
        return sdir, self._read_json(mpath)

    def _save_stage_manifest(self, sdir: Path, manifest: Dict[str, Any]) -> None:
        manifest["updated_at"] = now_iso()
        self._write_json(sdir / "manifest.json", manifest)

    @staticmethod
    def _draw_checkerboard(img: Image.Image, box: Tuple[int, int, int, int], tile: int = 8) -> None:
        x0, y0, x1, y1 = box
        d = ImageDraw.Draw(img)
        c1 = (206, 211, 218, 255)
        c2 = (164, 171, 181, 255)
        for y in range(y0, y1, tile):
            row_idx = (y - y0) // tile
            for x in range(x0, x1, tile):
                col_idx = (x - x0) // tile
                color = c1 if (row_idx + col_idx) % 2 == 0 else c2
                d.rectangle([x, y, min(x + tile - 1, x1 - 1), min(y + tile - 1, y1 - 1)], fill=color)

    @staticmethod
    def _load_preview_font(size: int = 13):
        candidates = [
            "C:/Windows/Fonts/malgunbd.ttf",
            "C:/Windows/Fonts/malgun.ttf",
            "C:/Windows/Fonts/segoeui.ttf",
            "C:/Windows/Fonts/arial.ttf",
        ]
        for fp in candidates:
            if os.path.exists(fp):
                try:
                    return ImageFont.truetype(fp, size)
                except Exception:
                    pass
        return ImageFont.load_default()

    def create_art_stage_session(
        self,
        session_id: str,
        category: str,
        art_id: Optional[int] = None,
        target_name: str = "",
        target_size: str = "",
        concept: str = "",
        fulfill_request_id: Optional[str] = None,
        prompt: str = "",
        notes: str = "",
    ) -> Dict[str, Any]:
        if category not in ART_CATEGORIES:
            raise ValueError(f"Unknown category '{category}'. Valid: {list(ART_CATEGORIES.keys())}")
        sid = self._sanitize_stage_token(session_id, "session_id")
        sdir = self._stage_session_dir(sid)
        mpath = sdir / "manifest.json"
        if mpath.exists():
            raise ValueError(f"Art staging session already exists: '{sid}'")
        sdir.mkdir(parents=True, exist_ok=True)
        _, _, _, default_sz = ART_CATEGORIES[category]
        manifest: Dict[str, Any] = {
            "session_id": sid,
            "status": "review",
            "category": category,
            "art_id": int(art_id) if art_id is not None else None,
            "target_name": target_name.strip(),
            "target_size": target_size.strip() or default_sz,
            "concept": concept.strip(),
            "fulfill_request_id": fulfill_request_id.strip() if fulfill_request_id else None,
            "base_prompt": prompt.strip(),
            "notes": notes.strip(),
            "created_at": now_iso(),
            "updated_at": now_iso(),
            "approved_candidate": None,
            "approved_result": None,
            "feedback_log": [],
            "candidates": [],
        }
        self._save_stage_manifest(sdir, manifest)
        return {
            "session_id": sid,
            "session_dir": sdir.relative_to(self.root).as_posix(),
            "manifest": manifest,
        }

    def add_art_stage_candidate(
        self,
        session_id: str,
        source_file: str | Path,
        label: Optional[str] = None,
        prompt: str = "",
        notes: str = "",
        resize: Optional[str] = None,
    ) -> Dict[str, Any]:
        src = Path(source_file).resolve()
        if not src.exists():
            raise FileNotFoundError(f"Candidate image not found: {src}")
        sdir, manifest = self._load_stage_manifest(session_id)
        candidates: List[Dict[str, Any]] = manifest.setdefault("candidates", [])

        if label is None or not label.strip():
            # Auto-generate v1_A, v1_B, v1_C, ...
            used = {c["label"] for c in candidates}
            idx = 0
            while True:
                letter = chr(ord("A") + (idx % 26))
                rnd = 1 + (idx // 26)
                auto_lbl = f"v{rnd}_{letter}"
                if auto_lbl not in used:
                    label = auto_lbl
                    break
                idx += 1
        lbl = self._sanitize_stage_token(label, "label")
        dst = sdir / f"{lbl}.png"

        with Image.open(src) as im:
            rgba = im.convert("RGBA")
            if resize:
                m = re.match(r"^(\d+)x(\d+)$", resize.lower().strip())
                if not m:
                    raise ValueError("resize must be formatted as WxH, e.g. 80x80 or 320x80")
                rgba = rgba.resize((int(m.group(1)), int(m.group(2))), Image.Resampling.NEAREST)
            rgba.save(dst, "PNG")
            final_size = f"{rgba.width}x{rgba.height}"

        rel_file = dst.relative_to(self.root).as_posix()
        entry = {
            "label": lbl,
            "file": dst.name,
            "path": rel_file,
            "size": final_size,
            "prompt": prompt.strip(),
            "notes": notes.strip(),
            "added_at": now_iso(),
        }
        existing_idx = next((i for i, c in enumerate(candidates) if c["label"] == lbl), None)
        if existing_idx is not None:
            candidates[existing_idx] = entry
        else:
            candidates.append(entry)

        if manifest.get("status") != "approved":
            manifest["status"] = "review"
        self._save_stage_manifest(sdir, manifest)
        preview_info = self.rebuild_art_stage_preview(manifest["session_id"])
        return {
            "session_id": manifest["session_id"],
            "candidate": entry,
            "candidate_count": len(candidates),
            "preview_path": preview_info["preview_path"],
        }

    def add_art_stage_feedback(self, session_id: str, feedback: str) -> Dict[str, Any]:
        fb = (feedback or "").strip()
        if not fb:
            raise ValueError("feedback text must not be empty")
        sdir, manifest = self._load_stage_manifest(session_id)
        log = manifest.setdefault("feedback_log", [])
        entry = {"timestamp": now_iso(), "text": fb}
        log.append(entry)
        if manifest.get("status") == "approved":
            manifest["status"] = "review"
        self._save_stage_manifest(sdir, manifest)
        return {
            "session_id": manifest["session_id"],
            "feedback_count": len(log),
            "entry": entry,
        }

    def rebuild_art_stage_preview(self, session_id: str) -> Dict[str, Any]:
        sdir, manifest = self._load_stage_manifest(session_id)
        candidates: List[Dict[str, Any]] = manifest.get("candidates", [])
        preview_path = sdir / "preview_sheet.png"

        if not candidates:
            # Empty placeholder preview
            canvas = Image.new("RGBA", (420, 120), (26, 30, 38, 255))
            d = ImageDraw.Draw(canvas)
            font_h = self._load_preview_font(15)
            d.text((16, 46), f"Session '{manifest['session_id']}' — no candidates yet", fill=(210, 215, 224, 255), font=font_h)
            canvas.save(preview_path, "PNG")
            return {
                "session_id": manifest["session_id"],
                "preview_path": preview_path.relative_to(self.root).as_posix(),
                "size": f"{canvas.width}x{canvas.height}",
            }

        loaded_cards: List[Tuple[Dict[str, Any], Image.Image]] = []
        max_disp_w = 180
        max_disp_h = 140
        for c in candidates:
            cpath = sdir / c["file"]
            if not cpath.exists():
                continue
            with Image.open(cpath) as raw:
                im = raw.convert("RGBA")
                w, h = im.size
                # Determine crisp nearest-neighbor display image (1x + 2x for small sprites, capped box for large sheets)
                if max(w, h) <= 128:
                    scale2 = 2
                    disp = Image.new("RGBA", (w + 16 + w * scale2, h * scale2), (0, 0, 0, 0))
                    disp.alpha_composite(im, (0, (h * scale2 - h) // 2))
                    disp.alpha_composite(im.resize((w * scale2, h * scale2), Image.Resampling.NEAREST), (w + 16, 0))
                else:
                    scale = 1.0
                    if max(w, h) > 384:
                        scale = 384.0 / float(max(w, h))
                    elif max(w, h) <= 220:
                        scale = 2.0
                    nw = max(1, int(round(w * scale)))
                    nh = max(1, int(round(h * scale)))
                    disp = im.resize((nw, nh), Image.Resampling.NEAREST) if (nw != w or nh != h) else im.copy()
                max_disp_w = max(max_disp_w, disp.width + 24)
                max_disp_h = max(max_disp_h, disp.height + 24)
                loaded_cards.append((c, disp))

        cols = min(3, max(1, len(loaded_cards)))
        rows = (len(loaded_cards) + cols - 1) // cols
        card_w = max_disp_w
        label_h = 34
        card_h = label_h + max_disp_h
        pad = 16
        header_h = 46

        font_title = self._load_preview_font(14)
        font_lbl = self._load_preview_font(13)
        art_tag = f"Art ID: {manifest['art_id']}" if manifest.get("art_id") is not None else "Art ID: auto"
        hdr_text = (
            f"ART REVIEW: {manifest['session_id']}  |  {manifest['category']}  |  "
            f"{art_tag}  |  Target: {manifest.get('target_size', '')}  |  Status: {manifest.get('status', 'review').upper()}"
        )
        probe_draw = ImageDraw.Draw(Image.new("RGBA", (1, 1)))
        hdr_bbox = probe_draw.textbbox((0, 0), hdr_text, font=font_title)
        min_hdr_w = (hdr_bbox[2] - hdr_bbox[0]) + pad * 2

        total_w = max(pad + cols * (card_w + pad), min_hdr_w)
        total_h = header_h + pad + rows * (card_h + pad)
        canvas = Image.new("RGBA", (total_w, total_h), (24, 28, 36, 255))
        draw = ImageDraw.Draw(canvas)

        # Top studio header bar
        draw.rectangle([0, 0, total_w - 1, header_h - 1], fill=(34, 40, 52, 255))
        draw.line([(0, header_h - 1), (total_w - 1, header_h - 1)], fill=(78, 90, 112, 255), width=1)
        draw.text((pad, 14), hdr_text, fill=(242, 236, 218, 255), font=font_title)

        approved_lbl = manifest.get("approved_candidate")
        for idx, (c, disp) in enumerate(loaded_cards):
            r = idx // cols
            col = idx % cols
            cx = pad + col * (card_w + pad)
            cy = header_h + pad + r * (card_h + pad)
            is_approved = (approved_lbl is not None and c["label"] == approved_lbl)

            border_col = (242, 198, 72, 255) if is_approved else (84, 96, 118, 255)
            hdr_bg = (68, 56, 24, 255) if is_approved else (40, 47, 60, 255)

            # Card outer frame & header
            draw.rectangle([cx, cy, cx + card_w - 1, cy + card_h - 1], fill=(32, 37, 48, 255), outline=border_col, width=2 if is_approved else 1)
            draw.rectangle([cx + 1, cy + 1, cx + card_w - 2, cy + label_h - 1], fill=hdr_bg)
            tag = f"{c['label']}  ({c['size']})" + ("  [APPROVED]" if is_approved else "")
            draw.text((cx + 10, cy + 8), tag, fill=(255, 232, 148, 255) if is_approved else (232, 238, 246, 255), font=font_lbl)

            # Checkerboard body
            body_box = (cx + 2, cy + label_h, cx + card_w - 2, cy + card_h - 2)
            self._draw_checkerboard(canvas, body_box, tile=8)

            # Center sprite inside checkerboard area
            bw = body_box[2] - body_box[0]
            bh = body_box[3] - body_box[1]
            dx = body_box[0] + (bw - disp.width) // 2
            dy = body_box[1] + (bh - disp.height) // 2
            canvas.alpha_composite(disp, (dx, dy))

        canvas.save(preview_path, "PNG")
        return {
            "session_id": manifest["session_id"],
            "preview_path": preview_path.relative_to(self.root).as_posix(),
            "size": f"{canvas.width}x{canvas.height}",
            "candidate_count": len(loaded_cards),
        }

    def list_art_stage_sessions(self, status: str = "all") -> List[Dict[str, Any]]:
        if not self.staging_dir.exists():
            return []
        rows: List[Dict[str, Any]] = []
        for entry in sorted(self.staging_dir.iterdir()):
            if not entry.is_dir():
                continue
            mpath = entry / "manifest.json"
            if not mpath.exists():
                continue
            try:
                m = self._read_json(mpath)
            except Exception:
                continue
            st = m.get("status", "review")
            if status == "active":
                if st not in ("review", "hold"):
                    continue
            elif status != "all" and st != status:
                continue
            preview = entry / "preview_sheet.png"
            sel_cands = list(m.get("selected_candidates", []))
            app_cands = list(m.get("approved_candidates", []))
            if not app_cands and m.get("approved_candidate"):
                app_cands = [x.strip() for x in str(m["approved_candidate"]).split(",") if x.strip()]
            decision = m.get("review_decision")
            if not decision:
                if st == "hold":
                    decision = "hold"
                elif sel_cands:
                    decision = "select"
                else:
                    decision = "pending"
            rows.append({
                "session_id": m.get("session_id", entry.name),
                "status": st,
                "category": m.get("category", ""),
                "art_id": m.get("art_id"),
                "target_name": m.get("target_name", ""),
                "target_size": m.get("target_size", ""),
                "concept": m.get("concept", ""),
                "fulfill_request_id": m.get("fulfill_request_id"),
                "candidate_count": len(m.get("candidates", [])),
                "approved_candidate": m.get("approved_candidate"),
                "approved_candidates": app_cands,
                "review_decision": decision,
                "selected_candidates": sel_cands,
                "review_note": m.get("review_note", ""),
                "preview_path": preview.relative_to(self.root).as_posix() if preview.exists() else None,
                "updated_at": m.get("updated_at", ""),
            })
        return rows

    def get_art_stage_session(self, session_id: str) -> Dict[str, Any]:
        sdir, manifest = self._load_stage_manifest(session_id)
        preview = sdir / "preview_sheet.png"
        out = dict(manifest)
        out["session_dir"] = sdir.relative_to(self.root).as_posix()
        out["preview_path"] = preview.relative_to(self.root).as_posix() if preview.exists() else None
        out.setdefault("selected_candidates", [])
        out.setdefault("review_decision", "hold" if out.get("status") == "hold" else ("select" if out["selected_candidates"] else "pending"))
        out.setdefault("review_note", "")
        return out

    def set_art_stage_decision(
        self,
        session_id: str,
        decision: str,
        selected_candidates: Optional[List[str]] = None,
        note: str = "",
    ) -> Dict[str, Any]:
        if decision not in ("select", "hold", "pending"):
            raise ValueError("decision must be 'select', 'hold', or 'pending'")
        sdir, manifest = self._load_stage_manifest(session_id)
        avail = [c["label"] for c in manifest.get("candidates", [])]

        chosen: List[str] = []
        if decision == "select":
            raw = [str(x).strip() for x in (selected_candidates or []) if str(x).strip()]
            # Preserve candidate order & deduplicate
            seen = set()
            for lbl in raw:
                if lbl not in avail:
                    raise ValueError(f"Candidate '{lbl}' not found in '{session_id}'. Available: {avail}")
                if lbl not in seen:
                    chosen.append(lbl)
                    seen.add(lbl)
            if not chosen:
                raise ValueError("At least one candidate must be selected when decision='select' (use decision='hold' to defer all).")
            if manifest.get("status") in ("hold", "discarded"):
                manifest["status"] = "review"
        elif decision == "hold":
            chosen = []
            if manifest.get("status") != "approved":
                manifest["status"] = "hold"
        else:  # pending (reset)
            chosen = []
            if manifest.get("status") != "approved":
                manifest["status"] = "review"

        manifest["review_decision"] = decision
        manifest["selected_candidates"] = chosen
        note_clean = (note or "").strip()
        manifest["review_note"] = note_clean
        if note_clean:
            manifest.setdefault("feedback_log", []).append({
                "timestamp": datetime.datetime.now().strftime("%Y-%m-%d %H:%M:%S"),
                "text": f"[{decision.upper()}{(':' + ','.join(chosen)) if chosen else ''}] {note_clean}",
            })
        self._save_stage_manifest(sdir, manifest)
        return {
            "session_id": manifest["session_id"],
            "status": manifest["status"],
            "review_decision": decision,
            "selected_candidates": chosen,
            "review_note": note_clean,
        }

    def get_art_stage_decisions(self, status: str = "active") -> Dict[str, Any]:
        rows = self.list_art_stage_sessions(status=status)
        selected: List[Dict[str, Any]] = []
        held: List[Dict[str, Any]] = []
        undecided: List[Dict[str, Any]] = []
        approved: List[Dict[str, Any]] = []
        summary_lines: List[str] = []

        for r in rows:
            st = r["status"]
            dec = r["review_decision"]
            if st == "approved":
                approved.append(r)
            elif dec == "select" and r["selected_candidates"]:
                selected.append(r)
                aid_str = str(r["art_id"]) if r["art_id"] is not None else "auto"
                cands_str = ", ".join(r["selected_candidates"])
                note_part = f" ({r['review_note']})" if r["review_note"] else ""
                summary_lines.append(f"- {r['session_id']} (Art {aid_str}): {cands_str}{note_part}")
            elif dec == "hold" or st == "hold":
                held.append(r)
                aid_str = str(r["art_id"]) if r["art_id"] is not None else "auto"
                note_part = f" — 사유: {r['review_note']}" if r["review_note"] else ""
                summary_lines.append(f"- {r['session_id']} (Art {aid_str}): [전부 보류]{note_part}")
            else:
                undecided.append(r)

        header = f"[아트 모드] 시안 검토 결과 (채택 {len(selected)}건 / 보류 {len(held)}건 / 미정 {len(undecided)}건)"
        summary_text = "\n".join([header] + summary_lines) if summary_lines else header
        return {
            "status_filter": status,
            "counts": {
                "selected": len(selected),
                "hold": len(held),
                "undecided": len(undecided),
                "approved": len(approved),
            },
            "selected": selected,
            "hold": held,
            "undecided": undecided,
            "approved": approved,
            "summary_text": summary_text,
        }

    def approve_art_stage_multi(
        self,
        session_id: str,
        candidate_labels: List[str],
        overwrite: bool = True,
        cleanup: bool = False,
    ) -> Dict[str, Any]:
        clean_labels: List[str] = []
        seen = set()
        for lbl in candidate_labels:
            s = str(lbl).strip()
            if s and s not in seen:
                clean_labels.append(s)
                seen.add(s)
        if not clean_labels:
            raise ValueError("candidate_labels must contain at least one candidate label")
        if len(clean_labels) == 1:
            res = self.approve_art_stage_candidate(
                session_id, clean_labels[0], overwrite=overwrite, cleanup=cleanup
            )
            if not cleanup:
                sdir, manifest = self._load_stage_manifest(session_id)
                manifest["selected_candidates"] = list(clean_labels)
                manifest["approved_candidates"] = list(clean_labels)
                manifest["review_decision"] = "select"
                self._save_stage_manifest(sdir, manifest)
            return {
                "session_id": res["session_id"],
                "approved_candidates": clean_labels,
                "uploads": [res["upload"]],
                "cleaned_up": res["cleaned_up"],
                "preview_path": res["preview_path"],
            }

        sdir, manifest = self._load_stage_manifest(session_id)
        candidates: List[Dict[str, Any]] = manifest.get("candidates", [])
        cand_map = {c["label"]: c for c in candidates}
        for lbl in clean_labels:
            if lbl not in cand_map:
                raise ValueError(f"Candidate '{lbl}' not found in '{session_id}'. Available: {list(cand_map.keys())}")
            cpath = sdir / cand_map[lbl]["file"]
            if not cpath.exists():
                raise FileNotFoundError(f"Candidate file missing on disk: {cpath}")

        base_name = manifest.get("target_name") or manifest["session_id"]
        base_concept = manifest.get("concept") or base_name
        uploads: List[Dict[str, Any]] = []

        for idx, lbl in enumerate(clean_labels):
            c = cand_map[lbl]
            cpath = sdir / c["file"]
            if idx == 0:
                aid = manifest.get("art_id")
                tname = base_name
                freq = manifest.get("fulfill_request_id")
                conc = f"{base_concept} ({lbl})"
            else:
                aid = None  # Auto-allocate next available ID in same category
                tname = f"{base_name}_{lbl}"
                freq = None
                conc = f"{base_concept} ({lbl} 변형)"
            up = self.upload_art_resource(
                source_file=cpath,
                category=manifest["category"],
                art_id=aid,
                target_name=tname,
                concept=conc,
                fulfill_request_id=freq,
                overwrite=overwrite if idx == 0 else False,
            )
            uploads.append(up)

        manifest["status"] = "approved"
        manifest["review_decision"] = "select"
        manifest["selected_candidates"] = list(clean_labels)
        manifest["approved_candidate"] = ",".join(clean_labels)
        manifest["approved_candidates"] = list(clean_labels)
        manifest["approved_result"] = uploads[0]
        manifest["approved_results"] = uploads
        if manifest.get("art_id") is None and uploads:
            manifest["art_id"] = uploads[0].get("art_id")
        self._save_stage_manifest(sdir, manifest)

        cleaned = False
        preview_rel = None
        if cleanup:
            shutil.rmtree(sdir)
            cleaned = True
        else:
            prev = self.rebuild_art_stage_preview(manifest["session_id"])
            preview_rel = prev["preview_path"]

        return {
            "session_id": manifest["session_id"],
            "approved_candidates": clean_labels,
            "uploads": uploads,
            "cleaned_up": cleaned,
            "preview_path": preview_rel,
        }

    def apply_art_stage_decisions(
        self,
        session_ids: Optional[List[str]] = None,
        overwrite: bool = True,
    ) -> Dict[str, Any]:
        rows = self.list_art_stage_sessions(status="active")
        target_set = set(session_ids) if session_ids else None
        promoted: List[Dict[str, Any]] = []
        skipped_hold: List[str] = []
        skipped_pending: List[str] = []

        for r in rows:
            sid = r["session_id"]
            if target_set is not None and sid not in target_set:
                continue
            if r["review_decision"] == "select" and r["selected_candidates"]:
                res = self.approve_art_stage_multi(sid, r["selected_candidates"], overwrite=overwrite)
                promoted.append(res)
            elif r["review_decision"] == "hold" or r["status"] == "hold":
                skipped_hold.append(sid)
            else:
                skipped_pending.append(sid)

        return {
            "promoted_count": len(promoted),
            "promoted": promoted,
            "skipped_hold": skipped_hold,
            "skipped_pending": skipped_pending,
        }

    def approve_art_stage_candidate(
        self,
        session_id: str,
        candidate_label: str,
        overwrite: bool = False,
        art_id: Optional[int] = None,
        target_name: Optional[str] = None,
        concept: Optional[str] = None,
        fulfill_request_id: Optional[str] = None,
        resize: Optional[str] = None,
        cleanup: bool = False,
    ) -> Dict[str, Any]:
        sdir, manifest = self._load_stage_manifest(session_id)
        candidates: List[Dict[str, Any]] = manifest.get("candidates", [])
        cand = next((c for c in candidates if c["label"] == candidate_label), None)
        if cand is None:
            avail = [c["label"] for c in candidates]
            raise ValueError(f"Candidate '{candidate_label}' not found in session '{session_id}'. Available: {avail}")
        cand_path = sdir / cand["file"]
        if not cand_path.exists():
            raise FileNotFoundError(f"Candidate file missing on disk: {cand_path}")

        final_art_id = art_id if art_id is not None else manifest.get("art_id")
        final_name = target_name if target_name is not None else (manifest.get("target_name") or None)
        final_concept = concept if concept is not None else (manifest.get("concept") or cand.get("prompt") or "")
        final_req = fulfill_request_id if fulfill_request_id is not None else manifest.get("fulfill_request_id")

        upload_res = self.upload_art_resource(
            source_file=cand_path,
            category=manifest["category"],
            art_id=final_art_id,
            target_name=final_name,
            resize=resize,
            concept=final_concept,
            fulfill_request_id=final_req,
            overwrite=overwrite,
        )

        manifest["status"] = "approved"
        manifest["approved_candidate"] = candidate_label
        manifest["approved_result"] = upload_res
        if final_art_id is None:
            manifest["art_id"] = upload_res.get("art_id")
        self._save_stage_manifest(sdir, manifest)

        cleaned = False
        preview_rel = None
        if cleanup:
            shutil.rmtree(sdir)
            cleaned = True
        else:
            prev = self.rebuild_art_stage_preview(manifest["session_id"])
            preview_rel = prev["preview_path"]

        return {
            "session_id": manifest["session_id"],
            "approved_candidate": candidate_label,
            "upload": upload_res,
            "cleaned_up": cleaned,
            "preview_path": preview_rel,
        }

    def discard_art_stage_session(self, session_id: str, delete_files: bool = True) -> Dict[str, Any]:
        sdir, manifest = self._load_stage_manifest(session_id)
        sid = manifest["session_id"]
        if delete_files:
            shutil.rmtree(sdir)
            return {"session_id": sid, "action": "deleted"}
        manifest["status"] = "discarded"
        self._save_stage_manifest(sdir, manifest)
        return {"session_id": sid, "action": "marked_discarded"}

    def clean_art_stage_sessions(self, status: str = "approved") -> Dict[str, Any]:
        if status not in ("approved", "discarded", "all"):
            raise ValueError("status must be 'approved', 'discarded', or 'all'")
        sessions = self.list_art_stage_sessions(status=status)
        removed: List[str] = []
        for s in sessions:
            sdir = self._stage_session_dir(s["session_id"])
            if sdir.exists():
                shutil.rmtree(sdir)
                removed.append(s["session_id"])
        return {"status_filter": status, "removed_count": len(removed), "removed": removed}

    # ==================================================================
    # 10. WEAPON HAND-SOCKET EDITOR (data/weapon_sockets.json)
    # ==================================================================
    def _load_weapon_sockets_doc(self) -> Dict[str, Any]:
        if not self.weapon_sockets_path.exists():
            return {"version": 1, "sheets": {}}
        data = self._read_json(self.weapon_sockets_path)
        if not isinstance(data, dict):
            return {"version": 1, "sheets": {}}
        data.setdefault("version", 1)
        data.setdefault("sheets", {})
        return data

    def _save_weapon_sockets_doc(self, data: Dict[str, Any]) -> None:
        self._write_json(self.weapon_sockets_path, data)

    @staticmethod
    def _normalize_angle_deg(deg: float) -> float:
        a = ((float(deg) + 180.0) % 360.0) - 180.0
        return round(a, 1)

    def list_weapon_socket_sheets(self) -> List[Dict[str, Any]]:
        doc = self._load_weapon_sockets_doc()
        art_map = {e["art_id"]: e["path"] for e in self.list_art_mappings()}
        rows: List[Dict[str, Any]] = []
        for k, sh in sorted(doc.get("sheets", {}).items(), key=lambda kv: int(kv[0])):
            aid = int(sh.get("art_id", int(k)))
            rows.append({
                "art_id": aid,
                "name": sh.get("name", f"Art {aid}"),
                "path": art_map.get(aid, ""),
                "frame_width": int(sh.get("frame_width", 96)),
                "frame_height": int(sh.get("frame_height", 96)),
                "frames": int(sh.get("frames", 4)),
                "directions": int(sh.get("directions", 8)),
            })
        return rows

    def get_weapon_socket_sheet(self, art_id: int) -> Dict[str, Any]:
        doc = self._load_weapon_sockets_doc()
        key = str(int(art_id))
        sh = doc.get("sheets", {}).get(key)
        if sh is None:
            raise ValueError(f"Weapon socket sheet not found for Art ID {art_id}")
        art_map = {e["art_id"]: e["path"] for e in self.list_art_mappings()}
        out = copy.deepcopy(sh)
        out["art_id"] = int(sh.get("art_id", art_id))
        out["path"] = art_map.get(int(art_id), "")
        return out

    def register_weapon_socket_sheet(
        self,
        art_id: int,
        name: str = "",
        frame_width: int = 96,
        frame_height: int = 96,
        frames: int = 4,
        directions: int = 8,
    ) -> Dict[str, Any]:
        aid = int(art_id)
        art_map = {e["art_id"]: e["path"] for e in self.list_art_mappings()}
        if aid not in art_map:
            raise ValueError(f"Art ID {aid} is not registered in data/art_mapping.txt")
        doc = self._load_weapon_sockets_doc()
        key = str(aid)
        if key in doc["sheets"]:
            raise ValueError(f"Weapon socket sheet already exists for Art ID {aid}")
        cx = round(frame_width * 0.5, 1)
        cy = round(frame_height * 0.65, 1)
        sockets = {
            str(d): [{"x": cx, "y": cy, "angle": 0.0, "behind": (d in (3, 4, 5))} for _ in range(frames)]
            for d in range(directions)
        }
        entry = {
            "name": name.strip() or f"Art {aid}",
            "art_id": aid,
            "frame_width": int(frame_width),
            "frame_height": int(frame_height),
            "frames": int(frames),
            "directions": int(directions),
            "sockets": sockets,
        }
        doc["sheets"][key] = entry
        self._save_weapon_sockets_doc(doc)
        return self.get_weapon_socket_sheet(aid)

    def set_weapon_socket(
        self,
        art_id: int,
        direction: int,
        frame: int,
        x: float,
        y: float,
        angle: Optional[float] = None,
        behind: Optional[bool] = None,
    ) -> Dict[str, Any]:
        d = int(direction)
        f = int(frame)
        if not (0 <= d <= 7):
            raise ValueError("direction must be 0..7")
        if not (0 <= f <= 3):
            raise ValueError("frame must be 0..3")
        doc = self._load_weapon_sockets_doc()
        key = str(int(art_id))
        if key not in doc.get("sheets", {}):
            raise ValueError(f"Weapon socket sheet not found for Art ID {art_id}")
        sh = doc["sheets"][key]
        socks = sh.setdefault("sockets", {})
        dk = str(d)
        arr = socks.setdefault(dk, [{"x": 48.0, "y": 62.4, "angle": 0.0, "behind": False} for _ in range(4)])
        while len(arr) <= f:
            arr.append({"x": 48.0, "y": 62.4, "angle": 0.0, "behind": False})
        cur = arr[f]
        cur["x"] = round(float(x), 1)
        cur["y"] = round(float(y), 1)
        if angle is not None:
            cur["angle"] = self._normalize_angle_deg(angle)
        if behind is not None:
            cur["behind"] = bool(behind)
        self._save_weapon_sockets_doc(doc)
        return {"art_id": int(art_id), "direction": d, "frame": f, "socket": cur}

    def save_weapon_socket_sheet(self, art_id: int, sheet_data: Dict[str, Any]) -> Dict[str, Any]:
        doc = self._load_weapon_sockets_doc()
        key = str(int(art_id))
        clean = copy.deepcopy(sheet_data)
        clean.pop("path", None)
        clean["art_id"] = int(art_id)
        doc.setdefault("sheets", {})[key] = clean
        self._save_weapon_sockets_doc(doc)
        return self.get_weapon_socket_sheet(int(art_id))

    def mirror_weapon_sockets(self, art_id: int, from_right: bool = True) -> Dict[str, Any]:
        """
        Mirrors symmetric East<->West direction pairs: (SE 7 <-> SW 1), (E 6 <-> W 2), (NE 5 <-> NW 3).
        x' = frame_width - x, y' = y, angle' = normalize(180 - angle), behind' = behind.
        """
        doc = self._load_weapon_sockets_doc()
        key = str(int(art_id))
        if key not in doc.get("sheets", {}):
            raise ValueError(f"Weapon socket sheet not found for Art ID {art_id}")
        sh = doc["sheets"][key]
        fw = float(sh.get("frame_width", 96))
        socks = sh.setdefault("sockets", {})
        pairs = [(7, 1), (6, 2), (5, 3)] if from_right else [(1, 7), (2, 6), (3, 5)]
        mirrored_dirs = []
        for src_d, dst_d in pairs:
            src_arr = socks.get(str(src_d), [])
            dst_arr = []
            for item in src_arr:
                dst_arr.append({
                    "x": round(fw - float(item.get("x", fw * 0.5)), 1),
                    "y": round(float(item.get("y", 62.4)), 1),
                    "angle": self._normalize_angle_deg(180.0 - float(item.get("angle", 0.0))),
                    "behind": bool(item.get("behind", False)),
                })
            socks[str(dst_d)] = dst_arr
            mirrored_dirs.append(f"{src_d}->{dst_d}")
        self._save_weapon_sockets_doc(doc)
        return {"art_id": int(art_id), "mirrored": mirrored_dirs}

    def copy_weapon_socket_sheet(self, src_art_id: int, dst_art_id: int) -> Dict[str, Any]:
        doc = self._load_weapon_sockets_doc()
        sk = str(int(src_art_id))
        dk = str(int(dst_art_id))
        if sk not in doc.get("sheets", {}):
            raise ValueError(f"Source socket sheet not found: Art ID {src_art_id}")
        if dk not in doc.get("sheets", {}):
            raise ValueError(f"Destination socket sheet not found: Art ID {dst_art_id}")
        doc["sheets"][dk]["sockets"] = copy.deepcopy(doc["sheets"][sk]["sockets"])
        doc["sheets"][dk]["frame_width"] = doc["sheets"][sk].get("frame_width", 96)
        doc["sheets"][dk]["frame_height"] = doc["sheets"][sk].get("frame_height", 96)
        self._save_weapon_sockets_doc(doc)
        return {"src_art_id": int(src_art_id), "dst_art_id": int(dst_art_id), "copied": True}

    def validate_weapon_sockets(self) -> Dict[str, Any]:
        issues: List[str] = []
        if not self.weapon_sockets_path.exists():
            return {"ok": True, "issues": issues}
        doc = self._load_weapon_sockets_doc()
        art_ids = {e["art_id"] for e in self.list_art_mappings()}
        for k, sh in doc.get("sheets", {}).items():
            try:
                aid = int(sh.get("art_id", int(k)))
            except Exception:
                issues.append(f"[weapon_sockets.json] Invalid sheet art_id key '{k}'")
                continue
            if aid not in art_ids:
                issues.append(f"[weapon_sockets.json] Sheet '{k}' references missing art_id {aid}")
            socks = sh.get("sockets", {})
            if not isinstance(socks, dict):
                issues.append(f"[weapon_sockets.json] Sheet {aid} missing sockets object")
                continue
            for d in range(8):
                arr = socks.get(str(d))
                if not isinstance(arr, list) or len(arr) < 4:
                    issues.append(f"[weapon_sockets.json] Sheet {aid} dir {d} must have 4 frame entries")
        return {"ok": len(issues) == 0, "issues": issues}

    # ==================================================================
    # 11. STORY / SCENARIO DRAFT & FEEDBACK WORKFLOW (docs/designer/story/)
    # ==================================================================
    def _story_dir(self) -> Path:
        p = self.root / "docs" / "designer" / "story"
        p.mkdir(parents=True, exist_ok=True)
        return p

    def _story_paths(self, story_id: str) -> Tuple[Path, Path]:
        sid = story_id.strip()
        if not re.match(r"^[a-zA-Z0-9_\-]+$", sid):
            raise ValueError("story_id must contain only ASCII letters, digits, '_' or '-'")
        d = self._story_dir()
        return d / f"{sid}.json", d / f"{sid}.md"

    def list_stories(self, status: str = "all") -> List[Dict[str, Any]]:
        d = self._story_dir()
        rows: List[Dict[str, Any]] = []
        for jf in sorted(d.glob("*.json")):
            try:
                data = json.loads(jf.read_text(encoding="utf-8"))
            except Exception:
                continue
            st = data.get("status", "draft")
            if status != "all" and st != status:
                continue
            fbs = data.get("feedback_history", [])
            open_fb = sum(1 for fb in fbs if fb.get("status", "open") == "open")
            rows.append({
                "story_id": data.get("story_id", jf.stem),
                "title": data.get("title", jf.stem),
                "game_title_proposal": data.get("game_title_proposal", ""),
                "version": int(data.get("version", 1)),
                "status": st,
                "chapter_count": len(data.get("chapters", [])),
                "open_feedback": open_fb,
                "total_feedback": len(fbs),
                "md_path": str((d / f"{jf.stem}.md").relative_to(self.root)).replace("\\", "/"),
                "updated_at": data.get("updated_at", ""),
            })
        return rows

    def get_story(self, story_id: str) -> Dict[str, Any]:
        jpath, mpath = self._story_paths(story_id)
        if not jpath.exists():
            raise ValueError(f"Story scenario not found: '{story_id}'")
        data = json.loads(jpath.read_text(encoding="utf-8"))
        data["json_path"] = str(jpath.relative_to(self.root)).replace("\\", "/")
        data["md_path"] = str(mpath.relative_to(self.root)).replace("\\", "/")
        return data

    def render_story_markdown(self, story_id: str) -> Dict[str, Any]:
        jpath, mpath = self._story_paths(story_id)
        if not jpath.exists():
            raise ValueError(f"Story scenario not found: '{story_id}'")
        data = json.loads(jpath.read_text(encoding="utf-8"))

        status_badge = {
            "draft": "초안 (`draft`)",
            "review": "검토 및 피드백 대기 (`review`)",
            "approved": "확정 승인 (`approved`)",
        }.get(data.get("status", "review"), data.get("status", "review"))

        lines: List[str] = [
            f"# {data.get('title', story_id)}",
            "",
            f"> **시나리오 ID**: `{data.get('story_id', story_id)}` | **버전**: `v{data.get('version', 1)}` | **상태**: {status_badge} | **최종 갱신**: `{data.get('updated_at', '')}`",
            "",
        ]
        if data.get("game_title_proposal"):
            lines.append(f"- **제안 게임 타이틀**: **{data['game_title_proposal']}**")
        if data.get("protagonist"):
            lines.append(f"- **주인공 설정**: {data['protagonist']}")
        if data.get("hometown"):
            lines.append(f"- **고향 마을**: {data['hometown']}")
        if data.get("resource_concept"):
            lines.append(f"- **자원·성장 컨셉**: {data['resource_concept']}")
        lines.append("")

        if data.get("premise"):
            lines.extend([
                "---",
                "",
                "## 1. 프롤로그 및 핵심 서사",
                "",
                data["premise"].strip(),
                "",
            ])

        route = data.get("historical_route", [])
        if route:
            lines.extend([
                "---",
                "",
                "## 2. 한양 → 장백산(백두산) 낙향 여정 (조선시대 실존 지명 고증)",
                "",
                "| 단계 | 지명 (한자) | 권역/역할 | 서사적 의미 |",
                "| :---: | :--- | :--- | :--- |",
            ])
            for idx, stop in enumerate(route, start=1):
                lines.append(
                    f"| {idx} | **{stop.get('name', '')}** | {stop.get('region', '')} | {stop.get('note', '')} |"
                )
            lines.append("")

        chapters = data.get("chapters", [])
        if chapters:
            lines.extend([
                "---",
                "",
                "## 3. 연속 스토리 퀘스트 & 챕터 구성",
                "",
            ])
            for idx, ch in enumerate(chapters, start=1):
                cid = ch.get("chapter_id", f"ch{idx}")
                lines.append(f"### [{cid}] {ch.get('title', '')}")
                meta_parts = []
                if ch.get("location"):
                    meta_parts.append(f"**무대**: {ch['location']}")
                if ch.get("quest_id"):
                    meta_parts.append(f"**연계 퀘스트**: `{ch['quest_id']}`")
                if ch.get("prereq_quest_id"):
                    meta_parts.append(f"**선행**: `{ch['prereq_quest_id']}`")
                if ch.get("key_npcs"):
                    meta_parts.append("**등장 NPC**: " + ", ".join(ch["key_npcs"]))
                if meta_parts:
                    lines.append("- " + " | ".join(meta_parts))
                if ch.get("milestone"):
                    lines.append(f"- **핵심 보상/전환점**: {ch['milestone']}")
                if ch.get("summary"):
                    lines.extend(["", ch["summary"].strip()])
                if ch.get("dialogue_beat"):
                    lines.extend(["", f"> {ch['dialogue_beat'].strip()}"])
                if ch.get("open_questions"):
                    lines.append("")
                    lines.append("**검토 포인트:**")
                    for q in ch["open_questions"]:
                        lines.append(f"- {q}")
                lines.append("")

        fbs = data.get("feedback_history", [])
        lines.extend([
            "---",
            "",
            "## 4. 피드백 이력 및 검토 방법",
            "",
            "아래 CLI 명령으로 특정 챕터나 전체 시나리오에 피드백을 남기고 다음 버전(`v2`, `v3`...)으로 다듬은 뒤 최종 승인할 수 있습니다:",
            "```powershell",
            f"python tools/designer_tool.py story feedback --id {story_id} --target ch3 --text \"피드백 내용\"",
            f"python tools/designer_tool.py story approve --id {story_id} --note \"1막 확정\"",
            "```",
            "",
        ])
        if not fbs:
            lines.append("_아직 등록된 피드백이 없습니다. 챕터 구성·지명·대사 톤·도력 각성 타이밍에 대해 자유롭게 피드백해 주세요._")
        else:
            lines.extend([
                "| ID | 버전 | 대상 | 상태 | 피드백 내용 | 반영 메모 |",
                "| :---: | :---: | :---: | :---: | :--- | :--- |",
            ])
            for fb in fbs:
                st_label = "미해결" if fb.get("status", "open") == "open" else "반영완료"
                lines.append(
                    f"| `{fb.get('id','')}` | v{fb.get('version',1)} | `{fb.get('target','general')}` | {st_label} | {fb.get('text','')} | {fb.get('resolution','')} |"
                )
        lines.append("")

        revs = data.get("revision_log", [])
        if revs:
            lines.extend(["### 개정 이력", ""])
            for rv in revs:
                lines.append(f"- **v{rv.get('version', 1)}** (`{rv.get('at', '')}`): {rv.get('note', '')}")
            lines.append("")

        mpath.write_text("\n".join(lines), encoding="utf-8")
        return {
            "story_id": story_id,
            "md_path": str(mpath.relative_to(self.root)).replace("\\", "/"),
            "version": int(data.get("version", 1)),
            "status": data.get("status", "review"),
        }

    def create_story(self, story_id: str, payload: Dict[str, Any], status: str = "review", overwrite: bool = False) -> Dict[str, Any]:
        jpath, _ = self._story_paths(story_id)
        if jpath.exists() and not overwrite:
            raise ValueError(f"Story '{story_id}' already exists (use story revise or --overwrite)")
        if status not in ("draft", "review", "approved"):
            raise ValueError("status must be draft, review, or approved")
        ts = now_iso()
        doc = copy.deepcopy(payload)
        doc["story_id"] = story_id.strip()
        doc.setdefault("title", story_id)
        doc["version"] = 1
        doc["status"] = status
        doc.setdefault("historical_route", [])
        doc.setdefault("chapters", [])
        doc.setdefault("feedback_history", [])
        doc["revision_log"] = [{"version": 1, "note": payload.get("revision_note", "초안 생성"), "at": ts}]
        doc["created_at"] = ts
        doc["updated_at"] = ts
        jpath.write_text(json.dumps(doc, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
        rendered = self.render_story_markdown(story_id)
        return {**rendered, "json_path": str(jpath.relative_to(self.root)).replace("\\", "/")}

    def revise_story(
        self,
        story_id: str,
        updates: Dict[str, Any],
        note: str = "피드백 반영 개정",
        resolve_feedback: bool = False,
        status: Optional[str] = None,
    ) -> Dict[str, Any]:
        jpath, _ = self._story_paths(story_id)
        if not jpath.exists():
            raise ValueError(f"Story scenario not found: '{story_id}'")
        doc = json.loads(jpath.read_text(encoding="utf-8"))
        for k, v in updates.items():
            if k not in ("story_id", "version", "created_at", "feedback_history", "revision_log"):
                doc[k] = v
        new_ver = int(doc.get("version", 1)) + 1
        ts = now_iso()
        doc["version"] = new_ver
        if status in ("draft", "review", "approved"):
            doc["status"] = status
        else:
            doc["status"] = "review"
        if resolve_feedback:
            for fb in doc.get("feedback_history", []):
                if fb.get("status", "open") == "open":
                    fb["status"] = "resolved"
                    fb["resolution"] = f"v{new_ver} 반영 ({note})"
        doc.setdefault("revision_log", []).append({"version": new_ver, "note": note, "at": ts})
        doc["updated_at"] = ts
        jpath.write_text(json.dumps(doc, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
        return self.render_story_markdown(story_id)

    def add_story_feedback(self, story_id: str, text: str, target: str = "general") -> Dict[str, Any]:
        if not text.strip():
            raise ValueError("feedback text is required")
        jpath, _ = self._story_paths(story_id)
        if not jpath.exists():
            raise ValueError(f"Story scenario not found: '{story_id}'")
        doc = json.loads(jpath.read_text(encoding="utf-8"))
        fbs = doc.setdefault("feedback_history", [])
        fb_id = f"FB-{len(fbs) + 1:02d}"
        ts = now_iso()
        entry = {
            "id": fb_id,
            "version": int(doc.get("version", 1)),
            "target": target.strip() or "general",
            "text": text.strip(),
            "status": "open",
            "resolution": "",
            "at": ts,
        }
        fbs.append(entry)
        doc["status"] = "review"
        doc["updated_at"] = ts
        jpath.write_text(json.dumps(doc, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
        rendered = self.render_story_markdown(story_id)
        return {**rendered, "feedback": entry}

    def resolve_story_feedback(self, story_id: str, feedback_id: str, resolution: str = "반영 완료") -> Dict[str, Any]:
        jpath, _ = self._story_paths(story_id)
        if not jpath.exists():
            raise ValueError(f"Story scenario not found: '{story_id}'")
        doc = json.loads(jpath.read_text(encoding="utf-8"))
        hit = next((fb for fb in doc.get("feedback_history", []) if fb.get("id") == feedback_id), None)
        if hit is None:
            raise ValueError(f"Feedback ID not found: '{feedback_id}'")
        hit["status"] = "resolved"
        hit["resolution"] = resolution.strip() or "반영 완료"
        doc["updated_at"] = now_iso()
        jpath.write_text(json.dumps(doc, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
        return self.render_story_markdown(story_id)

    def approve_story(self, story_id: str, note: str = "시나리오 최종 승인") -> Dict[str, Any]:
        jpath, _ = self._story_paths(story_id)
        if not jpath.exists():
            raise ValueError(f"Story scenario not found: '{story_id}'")
        doc = json.loads(jpath.read_text(encoding="utf-8"))
        ts = now_iso()
        doc["status"] = "approved"
        doc["updated_at"] = ts
        doc.setdefault("revision_log", []).append({
            "version": int(doc.get("version", 1)),
            "note": f"[APPROVED] {note}",
            "at": ts,
        })
        jpath.write_text(json.dumps(doc, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
        return self.render_story_markdown(story_id)

    # ==================================================================
    # 12. ATOMIC-ACTION BOSS BEHAVIOR TREE & RL MDP EDITOR (data/bosses.json)
    # ==================================================================
    BOSS_ACTION_SPACE: Dict[str, Dict[str, Any]] = {
        "idle_reposition": {"mdp_id": 0, "desc": "거리 유지 / 측면 선회"},
        "chase_astar":     {"mdp_id": 1, "desc": "8방향 A* 플레이어 추적"},
        "melee_slam":      {"mdp_id": 2, "desc": "근접 강타 (cooldown, power_mult)"},
        "fireball_ring":   {"mdp_id": 3, "desc": "방사형 탄막 (cooldown, count, speed, power_mult)"},
        "aoe_telegraph":   {"mdp_id": 4, "desc": "예고 장판 폭격 (cooldown, radius, telegraph_sec, count, power_mult)"},
        "charge_dash":     {"mdp_id": 5, "desc": "예고 돌진 (cooldown, telegraph_sec)"},
        "summon_minions":  {"mdp_id": 6, "desc": "부하 소환 (cooldown, count, summon_monster_id)"},
        "enrage_roar":     {"mdp_id": 7, "desc": "광폭화 전환 포효"},
    }
    BOSS_BT_CONDITIONS: Tuple[str, ...] = (
        "hp_below", "hp_above", "dist_below", "dist_above",
        "enraged", "not_enraged", "cd_ready", "player_casting",
    )

    def list_boss_actions(self) -> List[Dict[str, Any]]:
        return [
            {"action": k, "mdp_id": v["mdp_id"], "description": v["desc"]}
            for k, v in self.BOSS_ACTION_SPACE.items()
        ]

    def list_boss_bts(self) -> List[Dict[str, Any]]:
        raw = self._read_json("data/bosses.json")
        out = []
        for b in raw.get("bosses", []):
            bt = b.get("behavior_tree")
            out.append({
                "id": b.get("id", ""),
                "name": b.get("name", ""),
                "has_behavior_tree": isinstance(bt, dict),
                "root_type": bt.get("type", "") if isinstance(bt, dict) else "",
                "root_children": len(bt.get("children", [])) if isinstance(bt, dict) else 0,
            })
        return out

    def get_boss_bt(self, boss_id: str) -> Dict[str, Any]:
        raw = self._read_json("data/bosses.json")
        b = next((x for x in raw.get("bosses", []) if x.get("id") == boss_id), None)
        if not b:
            raise ValueError(f"Boss not found: '{boss_id}'")
        return {"id": boss_id, "name": b.get("name", boss_id), "behavior_tree": b.get("behavior_tree", {})}

    def set_boss_bt(self, boss_id: str, bt_root: Dict[str, Any]) -> Dict[str, Any]:
        raw = self._read_json("data/bosses.json")
        b = next((x for x in raw.get("bosses", []) if x.get("id") == boss_id), None)
        if not b:
            raise ValueError(f"Boss not found: '{boss_id}'")
        b["behavior_tree"] = bt_root
        self._write_json("data/bosses.json", raw)
        return {"id": boss_id, "updated": True, "behavior_tree": bt_root}

    def add_boss_bt_node(self, boss_id: str, parent_path: str, node: Dict[str, Any]) -> Dict[str, Any]:
        raw = self._read_json("data/bosses.json")
        b = next((x for x in raw.get("bosses", []) if x.get("id") == boss_id), None)
        if not b:
            raise ValueError(f"Boss not found: '{boss_id}'")
        cur = b.setdefault("behavior_tree", {"type": "selector", "name": "Root", "children": []})
        if parent_path and parent_path != "root":
            for tok in parent_path.split("."):
                cur = cur.get("children", [])[int(tok)]
        cur.setdefault("children", []).append(node)
        self._write_json("data/bosses.json", raw)
        return {"id": boss_id, "parent_path": parent_path, "added": node}

    def validate_boss_bts(self) -> Dict[str, Any]:
        issues: List[str] = []
        raw = self._read_json("data/bosses.json")
        monsters = {m["id"] for m in self._read_json("data/monsters.json").get("monsters", [])}
        valid_node_types = {"selector", "sequence", "condition", "action"}

        def _check(bid: str, node: Dict[str, Any], path: str) -> None:
            nt = node.get("type", "")
            if nt not in valid_node_types:
                issues.append(f"[bosses.json] Boss '{bid}' BT '{path}' unknown node type '{nt}'")
                return
            if nt == "condition":
                ck = node.get("cond", "")
                if ck not in self.BOSS_BT_CONDITIONS:
                    issues.append(f"[bosses.json] Boss '{bid}' BT '{path}' unknown condition '{ck}'")
            elif nt == "action":
                act = node.get("action", "")
                if act not in self.BOSS_ACTION_SPACE:
                    issues.append(f"[bosses.json] Boss '{bid}' BT '{path}' unknown atomic action '{act}'")
                smid = node.get("summon_monster_id", "")
                if smid and smid not in monsters:
                    issues.append(f"[bosses.json] Boss '{bid}' BT '{path}' summon_monster_id '{smid}' unknown")
            for idx, ch in enumerate(node.get("children", [])):
                _check(bid, ch, f"{path}.{idx}")

        for b in raw.get("bosses", []):
            bt = b.get("behavior_tree")
            if isinstance(bt, dict):
                _check(b.get("id", ""), bt, "root")
        return {"ok": len(issues) == 0, "issues": issues}

    # =========================================================================
    # 13. REGION EXPECTED-LEVEL & MONSTER ARCHETYPE BALANCE ENGINE
    # =========================================================================

    MONSTER_ARCHETYPES: Dict[str, Dict[str, Any]] = {
        "bruiser": {
            "label": "강력/힘 특화 (Bruiser)",
            "hp_mult": 1.18, "atk_mult": 1.24, "def_mult": 1.00,
            "speed_mult": 0.96, "cd_mult": 1.04,
            "base_crit": 14.0, "crit_per_lv": 0.45,
            "base_evasion": 2.0, "evasion_per_lv": 0.10,
            "str_w": 1.45, "agi_w": 0.85, "int_w": 0.70, "luk_w": 1.00,
        },
        "agile": {
            "label": "쾌속/민첩 특화 (Agile)",
            "hp_mult": 0.84, "atk_mult": 1.06, "def_mult": 0.78,
            "speed_mult": 1.24, "cd_mult": 0.80,
            "base_crit": 12.0, "crit_per_lv": 0.40,
            "base_evasion": 12.0, "evasion_per_lv": 0.50,
            "str_w": 0.90, "agi_w": 1.50, "int_w": 0.75, "luk_w": 1.20,
        },
        "mystic": {
            "label": "도술/지능 특화 (Mystic)",
            "hp_mult": 0.90, "atk_mult": 1.20, "def_mult": 0.76,
            "speed_mult": 0.94, "cd_mult": 0.96,
            "base_crit": 10.0, "crit_per_lv": 0.35,
            "base_evasion": 5.0, "evasion_per_lv": 0.20,
            "str_w": 0.65, "agi_w": 0.90, "int_w": 1.55, "luk_w": 1.05,
        },
        "tank": {
            "label": "철벽/방어 특화 (Tank)",
            "hp_mult": 1.42, "atk_mult": 0.92, "def_mult": 1.55,
            "speed_mult": 0.82, "cd_mult": 1.15,
            "base_crit": 5.0, "crit_per_lv": 0.15,
            "base_evasion": 1.0, "evasion_per_lv": 0.05,
            "str_w": 1.25, "agi_w": 0.65, "int_w": 0.75, "luk_w": 0.85,
        },
        "balanced": {
            "label": "균형형 (Balanced)",
            "hp_mult": 1.00, "atk_mult": 1.00, "def_mult": 1.00,
            "speed_mult": 1.00, "cd_mult": 1.00,
            "base_crit": 7.0, "crit_per_lv": 0.25,
            "base_evasion": 4.0, "evasion_per_lv": 0.15,
            "str_w": 1.00, "agi_w": 1.00, "int_w": 1.00, "luk_w": 1.00,
        },
    }

    DEFAULT_MAP_EXPECTED_LEVELS: Dict[str, int] = {
        "map_hanyang": 2,
        "map_pocheon": 4,
        "map_cheorwon": 6,
        "map_cheollyeong": 9,
        "map_hamheung": 12,
        "map_gapsan": 15,
        "map_hyesan": 18,
        "town": 12,
        "field": 14,
        "boss_room": 20,
        "lava_crypt": 24,
        "interior_inn": 1,
        "interior_elder": 1,
        "map_mindscape": 1,
    }

    DEFAULT_MONSTER_ARCHETYPES: Dict[str, str] = {
        "pheasant": "agile",
        "slime": "agile",
        "goblin": "agile",
        "mountain_wolf": "agile",
        "geuseundae": "agile",
        "jangsanbeom": "agile",
        "bulgae": "agile",
        "mountain_tiger": "bruiser",
        "club_dokkaebi": "bruiser",
        "dueoksini": "bruiser",
        "hanyang_podu_captain": "bruiser",
        "skeleton": "mystic",
        "ember_wraith": "mystic",
        "eoduksini": "mystic",
        "susalgwi": "mystic",
        "mangnyang": "mystic",
        "bulgasari": "tank",
        "hanyang_guard_spear": "tank",
        "hanyang_guard": "balanced",
        "hanyang_guard_lantern": "balanced",
    }

    def list_monster_archetypes(self) -> List[Dict[str, Any]]:
        out: List[Dict[str, Any]] = []
        for k, v in self.MONSTER_ARCHETYPES.items():
            row = {"archetype": k}
            row.update(v)
            out.append(row)
        return out

    def compute_monster_stats_for_level(
        self,
        level: int,
        archetype: str = "balanced",
        *,
        is_named: bool = False,
        ranged: bool = False,
    ) -> Dict[str, Any]:
        lv = max(1, min(30, int(level)))
        arch_key = archetype if archetype in self.MONSTER_ARCHETYPES else "balanced"
        a = self.MONSTER_ARCHETYPES[arch_key]
        elite_hp = 1.85 if is_named else 1.0
        elite_atk = 1.22 if is_named else 1.0
        elite_def = 1.28 if is_named else 1.0
        elite_rew = 2.40 if is_named else 1.0

        # Smooth Level 1..30 baseline aligned to Player max_level=30 growth curve
        base_hp = 52.0 + (lv - 1) * 26.0 + (lv - 1) ** 1.25 * 4.0
        base_atk = 10.0 + (lv - 1) * 3.2
        base_def = 2.0 + (lv - 1) * 1.35
        base_spd = 74.0 + min(22.0, (lv - 1) * 0.85)
        base_cd = max(0.70, 1.18 - (lv - 1) * 0.012)
        base_exp = 26.0 + (lv - 1) * 18.0 + (lv - 1) ** 1.18 * 3.0
        base_gold = 16.0 + (lv - 1) * 11.0

        max_hp = int(round(base_hp * a["hp_mult"] * elite_hp))
        atk = int(round(base_atk * a["atk_mult"] * elite_atk))
        defense = int(round(base_def * a["def_mult"] * elite_def))
        move_speed = round(max(48.0, min(140.0, base_spd * a["speed_mult"])), 1)
        attack_cd = round(max(0.55, min(1.65, base_cd * a["cd_mult"])), 2)
        exp_reward = int(round(base_exp * elite_rew))
        gold_reward = int(round(base_gold * elite_rew))

        base_stat = 4.0 + (lv - 1) * 1.4
        crit_chance = round(min(38.0, a["base_crit"] + (lv - 1) * a["crit_per_lv"] + (4.0 if is_named else 0.0)), 1)
        evasion = round(min(30.0, a["base_evasion"] + (lv - 1) * a["evasion_per_lv"]), 1)

        return {
            "level": lv,
            "archetype": arch_key,
            "stat_str": int(round(base_stat * a["str_w"])),
            "stat_agi": int(round(base_stat * a["agi_w"])),
            "stat_int": int(round(base_stat * a["int_w"])),
            "stat_luk": int(round(base_stat * a["luk_w"])),
            "max_hp": max(20, max_hp),
            "atk": max(4, atk),
            "def": max(1, defense),
            "move_speed": move_speed,
            "attack_cooldown": attack_cd,
            "crit_chance": crit_chance,
            "evasion": evasion,
            "exp_reward": max(10, exp_reward),
            "gold_reward": max(5, gold_reward),
            "ranged": bool(ranged or arch_key == "mystic"),
        }

    def get_balance_summary(self) -> Dict[str, Any]:
        maps_raw = self._read_json("data/maps.json")
        mons_raw = self._read_json("data/monsters.json")
        player_raw = self._read_json("data/player.json")
        mon_by_id = {m["id"]: m for m in mons_raw.get("monsters", [])}

        regions: List[Dict[str, Any]] = []
        for mp in maps_raw.get("maps", []):
            mid = mp["id"]
            exp_lv = int(mp.get("expected_level", self.DEFAULT_MAP_EXPECTED_LEVELS.get(mid, 1)))
            spawn_ids = sorted(set(s.get("monster_id", "") for s in mp.get("monster_spawns", []) if s.get("monster_id")))
            lvs = [int(mon_by_id[sid].get("level", 1)) for sid in spawn_ids if sid in mon_by_id]
            avg_lv = round(sum(lvs) / len(lvs), 1) if lvs else 0.0
            regions.append({
                "map_id": mid,
                "name": mp.get("name", mid),
                "type": mp.get("type", "field"),
                "expected_level": exp_lv,
                "spawn_monster_ids": spawn_ids,
                "avg_monster_level": avg_lv,
            })

        items_raw = self._read_json("data/items.json")
        item_by_id = {it["id"]: it for it in items_raw.get("items", [])}
        monsters: List[Dict[str, Any]] = []
        for m in mons_raw.get("monsters", []):
            drops = list(m.get("drop_table", []) or [])
            drop_parts = []
            for d in drops:
                iid = d.get("item_id", "")
                iname = item_by_id.get(iid, {}).get("name", iid)
                pct = int(round(float(d.get("chance", 0.0)) * 100))
                mn = int(d.get("min_count", 1))
                mx = int(d.get("max_count", mn))
                qty_s = f"x{mn}" if mn == mx else f"x{mn}~{mx}"
                drop_parts.append(f"{iname}({pct}% {qty_s})")
            monsters.append({
                "id": m["id"],
                "name": m.get("name", m["id"]),
                "level": int(m.get("level", 1)),
                "archetype": m.get("archetype", self.DEFAULT_MONSTER_ARCHETYPES.get(m["id"], "balanced")),
                "max_hp": int(m.get("max_hp", 50)),
                "atk": int(m.get("atk", 10)),
                "def": int(m.get("def", 2)),
                "move_speed": float(m.get("move_speed", 65.0)),
                "attack_cooldown": float(m.get("attack_cooldown", 1.2)),
                "crit_chance": float(m.get("crit_chance", 5.0)),
                "evasion": float(m.get("evasion", 0.0)),
                "exp_reward": int(m.get("exp_reward", 30)),
                "gold_reward": int(m.get("gold_reward", 20)),
                "drop_table": drops,
                "drop_summary": ", ".join(drop_parts) if drop_parts else "-",
                "stat_str": int(m.get("stat_str", 5)),
                "stat_agi": int(m.get("stat_agi", 5)),
                "stat_int": int(m.get("stat_int", 5)),
                "stat_luk": int(m.get("stat_luk", 5)),
                "is_named": bool(m.get("is_named", False)),
                "ranged": bool(m.get("ranged", False)),
            })

        return {
            "player_max_level": int(player_raw.get("max_level", 30)),
            "regions": regions,
            "monsters": monsters,
        }

    def set_monster_balance(
        self,
        monster_id: str,
        *,
        level: Optional[int] = None,
        archetype: Optional[str] = None,
        exp_reward: Optional[int] = None,
        gold_reward: Optional[int] = None,
        recompute_stats: bool = True,
    ) -> Dict[str, Any]:
        mons_raw = self._read_json("data/monsters.json")
        target = next((m for m in mons_raw.get("monsters", []) if m.get("id") == monster_id), None)
        if not target:
            raise ValueError(f"Monster not found: '{monster_id}'")
        need_recompute = recompute_stats and (level is not None or archetype is not None)
        if need_recompute:
            lv = int(level) if level is not None else int(target.get("level", 1))
            arch = archetype if archetype is not None else target.get("archetype", self.DEFAULT_MONSTER_ARCHETYPES.get(monster_id, "balanced"))
            if arch not in self.MONSTER_ARCHETYPES:
                raise ValueError(f"Unknown archetype '{arch}'. Valid: {list(self.MONSTER_ARCHETYPES.keys())}")
            computed = self.compute_monster_stats_for_level(
                lv, arch, is_named=bool(target.get("is_named", False)), ranged=bool(target.get("ranged", False))
            )
            computed["ranged"] = bool(target.get("ranged", False))
            target.update(computed)
        if exp_reward is not None:
            target["exp_reward"] = max(0, int(exp_reward))
        if gold_reward is not None:
            target["gold_reward"] = max(0, int(gold_reward))
        self._write_json("data/monsters.json", mons_raw)
        return {
            "id": monster_id,
            "updated": True,
            "stats": {
                "level": int(target.get("level", 1)),
                "archetype": target.get("archetype", "balanced"),
                "max_hp": int(target.get("max_hp", 50)),
                "atk": int(target.get("atk", 10)),
                "def": int(target.get("def", 2)),
                "evasion": float(target.get("evasion", 0.0)),
                "exp_reward": int(target.get("exp_reward", 30)),
                "gold_reward": int(target.get("gold_reward", 20)),
            },
        }

    def set_monster_drop_table(self, monster_id: str, drop_table: List[Dict[str, Any]]) -> Dict[str, Any]:
        items = {it["id"] for it in self._read_json("data/items.json").get("items", [])}
        mons_raw = self._read_json("data/monsters.json")
        target = next((m for m in mons_raw.get("monsters", []) if m.get("id") == monster_id), None)
        if not target:
            raise ValueError(f"Monster not found: '{monster_id}'")
        cleaned: List[Dict[str, Any]] = []
        for entry in drop_table:
            iid = str(entry.get("item_id", "")).strip()
            if iid not in items:
                raise ValueError(f"Unknown item_id '{iid}' in drop_table")
            chance = round(max(0.0, min(1.0, float(entry.get("chance", 0.25)))), 4)
            mn = max(1, int(entry.get("min_count", 1)))
            mx = max(mn, int(entry.get("max_count", mn)))
            cleaned.append({"item_id": iid, "chance": chance, "min_count": mn, "max_count": mx})
        target["drop_table"] = cleaned
        self._write_json("data/monsters.json", mons_raw)
        return {"id": monster_id, "updated": True, "drop_table": cleaned}

    def add_monster_drop(
        self,
        monster_id: str,
        item_id: str,
        chance: float = 0.25,
        min_count: int = 1,
        max_count: int = 1,
    ) -> Dict[str, Any]:
        mons_raw = self._read_json("data/monsters.json")
        target = next((m for m in mons_raw.get("monsters", []) if m.get("id") == monster_id), None)
        if not target:
            raise ValueError(f"Monster not found: '{monster_id}'")
        table = [dict(d) for d in (target.get("drop_table") or []) if d.get("item_id") != item_id]
        table.append({
            "item_id": item_id,
            "chance": round(max(0.0, min(1.0, float(chance))), 4),
            "min_count": max(1, int(min_count)),
            "max_count": max(max(1, int(min_count)), int(max_count)),
        })
        return self.set_monster_drop_table(monster_id, table)

    def remove_monster_drop(self, monster_id: str, item_id: str) -> Dict[str, Any]:
        mons_raw = self._read_json("data/monsters.json")
        target = next((m for m in mons_raw.get("monsters", []) if m.get("id") == monster_id), None)
        if not target:
            raise ValueError(f"Monster not found: '{monster_id}'")
        table = [dict(d) for d in (target.get("drop_table") or []) if d.get("item_id") != item_id]
        return self.set_monster_drop_table(monster_id, table)

    # --- Uniform Quest Reward Control & Cumulative Map EXP Progression Simulator ---

    DEFAULT_PROGRESSION_MAPS: List[str] = [
        "map_hanyang",
        "map_pocheon",
        "map_cheorwon",
        "map_cheollyeong",
        "map_hamheung",
        "map_gapsan",
        "map_hyesan",
        "town",
        "field",
        "boss_room",
        "lava_crypt",
    ]

    @staticmethod
    def classify_quest_kind(quest: Dict[str, Any]) -> str:
        qid = str(quest.get("id", "")).lower()
        if qid.startswith("ms1_") or qid.startswith("main_"):
            return "main"
        return "sub"

    @staticmethod
    def simulate_level_from_exp(total_exp: int, start_level: int = 1, max_level: int = 30) -> Dict[str, Any]:
        """Exact mirror of C++ EntityManager::GainExp (GetExpToNextLevel() == level * 100)."""
        lv = max(1, int(start_level))
        rem = max(0, int(total_exp))
        while lv < max_level and rem >= lv * 100:
            rem -= lv * 100
            lv += 1
        req = lv * 100
        pct = 100.0 if lv >= max_level else round((rem / float(max(1, req))) * 100.0, 1)
        return {
            "level": lv,
            "exp_in_level": rem,
            "exp_to_next": req,
            "progress_pct": pct,
            "exact_level": round(lv + (0.0 if lv >= max_level else rem / float(max(1, req))), 2),
        }

    def list_quest_rewards(
        self,
        map_id: Optional[str] = None,
        kind: str = "all",
    ) -> List[Dict[str, Any]]:
        quests_raw = self._read_json("data/quests.json").get("quests", [])
        npcs_by_id = {n["id"]: n for n in self._read_json("data/npcs.json").get("npcs", [])}
        items_by_id = {it["id"]: it for it in self._read_json("data/items.json").get("items", [])}
        maps_by_id = {m["id"]: m for m in self._read_json("data/maps.json").get("maps", [])}

        out: List[Dict[str, Any]] = []
        for q in quests_raw:
            qkind = self.classify_quest_kind(q)
            if kind and kind != "all" and qkind != kind:
                continue
            giver = q.get("giver_npc_id", "")
            qmap = npcs_by_id.get(giver, {}).get("map_id", "")
            if not qmap:
                qmap = "map_mindscape" if q.get("system_issued") else "town"
            # Normalize indoor village rooms to town for progression grouping if needed
            if qmap in ("interior_inn", "interior_elder"):
                qmap = "town"
            if map_id and map_id != "all" and qmap != map_id:
                continue
            rid = q.get("reward_item_id", "")
            out.append({
                "id": q["id"],
                "title": q.get("title", q["id"]),
                "kind": qkind,
                "map_id": qmap,
                "map_name": maps_by_id.get(qmap, {}).get("name", qmap),
                "giver_npc_id": giver,
                "exp_reward": int(q.get("reward_exp", 0)),
                "gold_reward": int(q.get("reward_gold", 0)),
                "reward_item_id": rid,
                "reward_item_name": items_by_id.get(rid, {}).get("name", rid) if rid else "",
            })
        return out

    def set_quest_reward(
        self,
        quest_id: str,
        *,
        exp_reward: Optional[int] = None,
        gold_reward: Optional[int] = None,
        reward_item_id: Optional[str] = None,
    ) -> Dict[str, Any]:
        quests_raw = self._read_json("data/quests.json")
        q = next((x for x in quests_raw.get("quests", []) if x.get("id") == quest_id), None)
        if not q:
            raise ValueError(f"Quest not found: '{quest_id}'")
        if exp_reward is not None:
            q["reward_exp"] = max(0, int(exp_reward))
        if gold_reward is not None:
            q["reward_gold"] = max(0, int(gold_reward))
        if reward_item_id is not None:
            rid = str(reward_item_id).strip()
            if rid:
                items = {it["id"] for it in self._read_json("data/items.json").get("items", [])}
                if rid not in items:
                    raise ValueError(f"Unknown reward_item_id '{rid}'")
            q["reward_item_id"] = rid
        self._write_json("data/quests.json", quests_raw)
        return {
            "id": quest_id,
            "updated": True,
            "exp_reward": int(q.get("reward_exp", 0)),
            "gold_reward": int(q.get("reward_gold", 0)),
            "reward_item_id": q.get("reward_item_id", ""),
        }

    def batch_scale_quest_rewards(
        self,
        *,
        exp_mult: Optional[float] = None,
        gold_mult: Optional[float] = None,
        map_id: Optional[str] = None,
        kind: str = "all",
        round_to: int = 5,
    ) -> Dict[str, Any]:
        quests_raw = self._read_json("data/quests.json")
        npcs_by_id = {n["id"]: n for n in self._read_json("data/npcs.json").get("npcs", [])}
        step = max(1, int(round_to))
        updated: List[Dict[str, Any]] = []
        for q in quests_raw.get("quests", []):
            qkind = self.classify_quest_kind(q)
            if kind and kind != "all" and qkind != kind:
                continue
            giver = q.get("giver_npc_id", "")
            qmap = npcs_by_id.get(giver, {}).get("map_id", "town")
            if qmap in ("interior_inn", "interior_elder"):
                qmap = "town"
            if map_id and map_id != "all" and qmap != map_id:
                continue
            if exp_mult is not None:
                raw_v = float(q.get("reward_exp", 0)) * float(exp_mult)
                q["reward_exp"] = max(0, int(round(raw_v / step) * step))
            if gold_mult is not None:
                raw_g = float(q.get("reward_gold", 0)) * float(gold_mult)
                q["reward_gold"] = max(0, int(round(raw_g / step) * step))
            updated.append({
                "id": q["id"],
                "map_id": qmap,
                "kind": qkind,
                "exp_reward": int(q.get("reward_exp", 0)),
                "gold_reward": int(q.get("reward_gold", 0)),
            })
        self._write_json("data/quests.json", quests_raw)
        return {"ok": True, "updated_count": len(updated), "quests": updated}

    def simulate_exp_progression(
        self,
        kills_per_map: Optional[Dict[str, int]] = None,
        default_kills: int = 8,
        include_boss_exp: bool = True,
    ) -> Dict[str, Any]:
        """Compute cumulative expected EXP & player level across ordered map progression:
        CumEXP(k) = sum_{i=1..k} (MainQuestEXP_i + SubQuestEXP_i + n_i * AvgMonsterEXP_i [+ BossEXP_i])
        """
        kills_map = {str(k): max(0, int(v)) for k, v in (kills_per_map or {}).items()}
        player_raw = self._read_json("data/player.json")
        start_lv = int(player_raw.get("start_level", 1))
        max_lv = int(player_raw.get("max_level", 30))

        maps_list = self._read_json("data/maps.json").get("maps", [])
        maps_by_id = {m["id"]: m for m in maps_list}
        mons_by_id = {m["id"]: m for m in self._read_json("data/monsters.json").get("monsters", [])}
        bosses_by_id = {b["id"]: b for b in self._read_json("data/bosses.json").get("bosses", [])}
        quest_rows = self.list_quest_rewards()

        # Order progression maps cleanly
        ordered_ids = [mid for mid in self.DEFAULT_PROGRESSION_MAPS if mid in maps_by_id]
        for mp in maps_list:
            mid = mp["id"]
            if mid not in ordered_ids and mid not in ("interior_inn", "interior_elder", "map_mindscape"):
                ordered_ids.append(mid)

        cum_main_only = 0
        cum_all = 0
        stages: List[Dict[str, Any]] = []

        for idx, mid in enumerate(ordered_ids, start=1):
            mp = maps_by_id[mid]
            exp_lv = int(mp.get("expected_level", self.DEFAULT_MAP_EXPECTED_LEVELS.get(mid, 1)))
            q_main = [q for q in quest_rows if q["map_id"] == mid and q["kind"] == "main"]
            q_sub = [q for q in quest_rows if q["map_id"] == mid and q["kind"] == "sub"]
            main_q_exp = sum(q["exp_reward"] for q in q_main)
            sub_q_exp = sum(q["exp_reward"] for q in q_sub)

            # Spawn-weighted average monster EXP on map i
            spawns = mp.get("monster_spawns", []) or []
            mon_counts: Dict[str, int] = {}
            for sp in spawns:
                mon_id = sp.get("monster_id", "")
                if mon_id in mons_by_id:
                    mon_counts[mon_id] = mon_counts.get(mon_id, 0) + 1
            total_spawns = sum(mon_counts.values())
            if total_spawns > 0:
                weighted_exp = sum(mons_by_id[k].get("exp_reward", 0) * cnt for k, cnt in mon_counts.items()) / float(total_spawns)
            else:
                weighted_exp = 0.0

            bs = mp.get("boss_spawn")
            boss_id = bs.get("boss_id", "") if isinstance(bs, dict) else mp.get("boss_id", "")
            boss_exp = int(bosses_by_id[boss_id].get("exp_reward", 0)) if (include_boss_exp and boss_id in bosses_by_id) else 0

            default_n = int(default_kills) if total_spawns > 0 else 0
            n_i = kills_map.get(mid, default_n)
            mon_exp_total = int(round(n_i * weighted_exp)) + boss_exp

            stage_main_exp = main_q_exp + mon_exp_total
            stage_all_exp = main_q_exp + sub_q_exp + mon_exp_total
            cum_main_only += stage_main_exp
            cum_all += stage_all_exp

            sim_main = self.simulate_level_from_exp(cum_main_only, start_lv, max_lv)
            sim_all = self.simulate_level_from_exp(cum_all, start_lv, max_lv)
            delta_all = sim_all["level"] - exp_lv
            if delta_all >= 3:
                pacing = "과성장"
            elif delta_all <= -3:
                pacing = "부족"
            else:
                pacing = "적정"

            stages.append({
                "stage_index": idx,
                "map_id": mid,
                "map_name": mp.get("name", mid),
                "expected_level": exp_lv,
                "kills_n": n_i,
                "avg_monster_exp": round(weighted_exp, 1),
                "boss_exp": boss_exp,
                "monster_exp": mon_exp_total,
                "main_quest_exp": main_q_exp,
                "sub_quest_exp": sub_q_exp,
                "main_quest_count": len(q_main),
                "sub_quest_count": len(q_sub),
                "stage_exp_main_only": stage_main_exp,
                "stage_exp_all": stage_all_exp,
                "cum_exp_main_only": cum_main_only,
                "cum_exp_all": cum_all,
                "sim_level_main_only": sim_main["level"],
                "sim_exact_main_only": sim_main["exact_level"],
                "sim_level_all": sim_all["level"],
                "sim_exact_all": sim_all["exact_level"],
                "delta_vs_expected_main": sim_main["level"] - exp_lv,
                "delta_vs_expected_all": delta_all,
                "pacing_status": pacing,
                "native_monsters": [
                    {
                        "id": k,
                        "name": mons_by_id[k].get("name", k),
                        "spawn_count": cnt,
                        "exp_reward": int(mons_by_id[k].get("exp_reward", 0)),
                    }
                    for k, cnt in mon_counts.items()
                ],
            })

        return {
            "formula": "EntityManager::GetExpToNextLevel() = level * 100",
            "start_level": start_lv,
            "max_level": max_lv,
            "default_kills": int(default_kills),
            "include_boss_exp": bool(include_boss_exp),
            "stages": stages,
        }

    def set_region_expected_level(
        self,
        map_id: str,
        expected_level: int,
        *,
        auto_scale_monsters: bool = True,
    ) -> Dict[str, Any]:
        lv = max(1, min(30, int(expected_level)))
        maps_raw = self._read_json("data/maps.json")
        mp = next((m for m in maps_raw.get("maps", []) if m.get("id") == map_id), None)
        if not mp:
            raise ValueError(f"Map not found: '{map_id}'")
        mp["expected_level"] = lv
        self._write_json("data/maps.json", maps_raw)

        scaled: List[Dict[str, Any]] = []
        if auto_scale_monsters:
            spawn_ids = sorted(set(s.get("monster_id", "") for s in mp.get("monster_spawns", []) if s.get("monster_id")))
            mons_raw = self._read_json("data/monsters.json")
            mon_by_id = {m["id"]: m for m in mons_raw.get("monsters", [])}
            for idx, mid in enumerate(spawn_ids):
                m = mon_by_id.get(mid)
                if not m:
                    continue
                arch = m.get("archetype", self.DEFAULT_MONSTER_ARCHETYPES.get(mid, "balanced"))
                # Spread monster levels naturally around expected_level (e.g. -1, 0, +1; Named = +1)
                offset = 1 if m.get("is_named", False) else (0 if len(spawn_ids) <= 1 else (idx % 3) - 1)
                m_lv = max(1, min(30, lv + offset))
                computed = self.compute_monster_stats_for_level(
                    m_lv, arch, is_named=bool(m.get("is_named", False)), ranged=bool(m.get("ranged", False))
                )
                computed["ranged"] = bool(m.get("ranged", False))
                m.update(computed)
                scaled.append({"id": mid, "level": m_lv, "archetype": arch, "max_hp": computed["max_hp"], "atk": computed["atk"]})
            self._write_json("data/monsters.json", mons_raw)
        return {"map_id": map_id, "expected_level": lv, "scaled_monsters": scaled}

    def auto_balance_all_regions(self) -> Dict[str, Any]:
        """Assigns expected_level to all maps and balances every monster around its primary region's expected level."""
        maps_raw = self._read_json("data/maps.json")
        mons_raw = self._read_json("data/monsters.json")

        # 1. Ensure every map has an explicit expected_level
        primary_regions: Dict[str, List[int]] = {}
        # Prefer dedicated story journey maps over hub wilderness (`town`/`field`) when picking a monster's primary level
        hub_maps = {"town", "field"}
        for mp in maps_raw.get("maps", []):
            mid = mp["id"]
            if "expected_level" not in mp:
                mp["expected_level"] = self.DEFAULT_MAP_EXPECTED_LEVELS.get(mid, 1)
            exp_lv = int(mp["expected_level"])
            for sp in mp.get("monster_spawns", []):
                mon_id = sp.get("monster_id", "")
                if not mon_id:
                    continue
                if mid not in hub_maps:
                    primary_regions.setdefault(mon_id, []).append(exp_lv)

        # Fallback for monsters only present in town/field/lava_crypt
        for mp in maps_raw.get("maps", []):
            exp_lv = int(mp.get("expected_level", 1))
            for sp in mp.get("monster_spawns", []):
                mon_id = sp.get("monster_id", "")
                if mon_id and mon_id not in primary_regions:
                    primary_regions.setdefault(mon_id, []).append(exp_lv)

        self._write_json("data/maps.json", maps_raw)

        # 2. Recompute all monsters around their primary region average expected level
        updated: List[Dict[str, Any]] = []
        for idx, m in enumerate(mons_raw.get("monsters", [])):
            mid = m["id"]
            arch = m.get("archetype") or self.DEFAULT_MONSTER_ARCHETYPES.get(mid, "balanced")
            lvs = primary_regions.get(mid, [1])
            avg_lv = int(round(sum(lvs) / len(lvs)))
            if m.get("is_named", False):
                avg_lv = min(30, avg_lv + 1)
            elif mid == "pheasant":
                avg_lv = max(1, min(3, avg_lv))
            elif mid == "slime":
                avg_lv = max(1, min(4, avg_lv))
            computed = self.compute_monster_stats_for_level(
                avg_lv, arch, is_named=bool(m.get("is_named", False)), ranged=bool(m.get("ranged", False))
            )
            computed["ranged"] = bool(m.get("ranged", False))
            m.update(computed)
            updated.append({
                "id": mid,
                "name": m.get("name", mid),
                "level": computed["level"],
                "archetype": computed["archetype"],
                "max_hp": computed["max_hp"],
                "atk": computed["atk"],
                "def": computed["def"],
                "move_speed": computed["move_speed"],
                "crit_chance": computed["crit_chance"],
                "evasion": computed["evasion"],
            })

        self._write_json("data/monsters.json", mons_raw)
        return {"ok": True, "regions_updated": len(maps_raw.get("maps", [])), "monsters_updated": len(updated), "monsters": updated}

    # =========================================================================
    # 14. AUDIO / BGM RESOURCE MANAGEMENT (data/audio.json + assets/music/)
    # =========================================================================

    @staticmethod
    def default_audio_manifest() -> Dict[str, Any]:
        return {
            "version": 1,
            "defaults": {
                "master_volume": 0.8,
                "bgm_volume": 0.7,
                "sfx_volume": 0.85,
                "bgm_fade_sec": 0.8,
            },
            "tracks": [],
        }

    @staticmethod
    def is_safe_ascii_filename(filename: str) -> bool:
        if not filename or "/" in filename or "\\" in filename:
            return False
        return bool(re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9._-]*", filename))

    @classmethod
    def sanitize_audio_filename(cls, raw_name: str, default_ext: str = ".ogg") -> str:
        name = Path(str(raw_name).strip()).name
        if not name:
            raise ValueError("영문 파일명이 비어 있습니다. 예: bgm_town.ogg")
        stem = Path(name).stem
        ext = Path(name).suffix.lower() or default_ext.lower()
        if ext not in AUDIO_ALLOWED_EXTS:
            raise ValueError(f"지원하지 않는 오디오 확장자 '{ext}'. 허용: {', '.join(AUDIO_ALLOWED_EXTS)}")
        # Replace spaces/hyphens with underscores, enforce strict ASCII for Windows raylib fopen compatibility
        cleaned_stem = re.sub(r"[\s\-]+", "_", stem).strip("_.")
        if not cleaned_stem or not re.fullmatch(r"[A-Za-z0-9_]+", cleaned_stem):
            raise ValueError(
                f"파일명 '{raw_name}'은(는) 영문/숫자/밑줄(_)만 사용해야 합니다 "
                "(Windows raylib 경로 호환성). 예: bgm_pyongyang_night.ogg"
            )
        return f"{cleaned_stem.lower()}{ext}"

    @staticmethod
    def normalize_audio_id(raw_id: str) -> str:
        s = re.sub(r"[\s\-]+", "_", str(raw_id).strip()).lower()
        if not s or not re.fullmatch(r"[a-z0-9_]+", s):
            raise ValueError(f"오디오 ID '{raw_id}'는 영문 소문자/숫자/밑줄(_)만 사용할 수 있습니다.")
        return s

    @staticmethod
    def parse_target_ids(target_ids: Any) -> List[str]:
        if target_ids is None:
            return []
        if isinstance(target_ids, str):
            raw_list = [tok.strip() for tok in target_ids.split(",")]
        elif isinstance(target_ids, (list, tuple, set)):
            raw_list = [str(tok).strip() for tok in target_ids]
        else:
            raise ValueError("target_ids must be a list of strings or comma-separated string")
        seen: set = set()
        out: List[str] = []
        for item in raw_list:
            if item and item not in seen:
                seen.add(item)
                out.append(item)
        return out

    def load_audio_manifest(self) -> Dict[str, Any]:
        if not self.audio_path.exists():
            data = self.default_audio_manifest()
            self._write_json(self.audio_path, data)
            return data
        raw = self._read_json(self.audio_path)
        if not isinstance(raw, dict):
            return self.default_audio_manifest()
        raw.setdefault("version", 1)
        raw.setdefault("defaults", self.default_audio_manifest()["defaults"])
        raw.setdefault("tracks", [])
        raw.setdefault("routing", [])
        return raw

    def save_audio_manifest(self, data: Dict[str, Any]) -> Dict[str, Any]:
        self._write_json(self.audio_path, data)
        return {"saved": "data/audio.json", "track_count": len(data.get("tracks", []))}

    def list_audio_target_candidates(self, target_type: str) -> List[Dict[str, str]]:
        tt = (target_type or "unassigned").strip().lower()
        if tt == "map":
            maps = self._read_json("data/maps.json").get("maps", [])
            return [
                {"id": m["id"], "label": f"{m['id']} — {m.get('name', m['id'])} ({m.get('type', 'field')})"}
                for m in maps
            ]
        if tt == "boss":
            bosses = self._read_json("data/bosses.json").get("bosses", [])
            return [
                {"id": b["id"], "label": f"{b['id']} — {b.get('name', b['id'])}"}
                for b in bosses
            ]
        if tt == "state":
            return [{"id": sid, "label": f"{sid} — {lbl}"} for sid, lbl in AUDIO_STATE_TARGETS]
        return []

    @staticmethod
    def format_audio_target_summary(track: Dict[str, Any]) -> str:
        tt = str(track.get("target_type", "unassigned") or "unassigned")
        tids = track.get("target_ids") or []
        label_map = {
            "unassigned": "미지정",
            "map": "맵 BGM",
            "state": "상태 BGM",
            "boss": "보스전 BGM",
            "combat": "전투/경보",
            "cutscene": "컷신/이벤트",
            "ui": "UI/시스템",
        }
        base = label_map.get(tt, tt)
        if tt == "unassigned" or not tids:
            return base
        return f"{base}: {', '.join(str(x) for x in tids)}"

    def _enrich_audio_track(self, tr: Dict[str, Any]) -> Dict[str, Any]:
        rel = str(tr.get("path", ""))
        full = self.root / rel if rel else None
        exists = bool(full and full.exists() and full.is_file())
        size_b = int(full.stat().st_size) if exists and full else 0
        out = copy.deepcopy(tr)
        out["exists"] = exists
        out["file_size_bytes"] = size_b
        out["file_size_mb"] = round(size_b / (1024.0 * 1024.0), 2) if size_b > 0 else 0.0
        out["target_summary"] = self.format_audio_target_summary(tr)
        return out

    def list_audio_resources(
        self,
        category: Optional[str] = None,
        target_type: Optional[str] = None,
    ) -> List[Dict[str, Any]]:
        manifest = self.load_audio_manifest()
        rows: List[Dict[str, Any]] = []
        for tr in manifest.get("tracks", []):
            if category and category != "all" and tr.get("category") != category:
                continue
            if target_type and target_type != "all" and tr.get("target_type") != target_type:
                continue
            rows.append(self._enrich_audio_track(tr))
        return rows

    def get_audio_resource(self, audio_id: str) -> Dict[str, Any]:
        manifest = self.load_audio_manifest()
        tr = next((x for x in manifest.get("tracks", []) if x.get("id") == audio_id), None)
        if tr is None:
            raise ValueError(f"Audio resource not found: '{audio_id}'")
        return self._enrich_audio_track(tr)

    def _validate_audio_targets(self, target_type: str, target_ids: List[str]) -> None:
        if target_type not in AUDIO_TARGET_TYPES:
            raise ValueError(f"Unknown target_type '{target_type}'. Valid: {list(AUDIO_TARGET_TYPES.keys())}")
        if target_type == "map" and target_ids:
            valid_maps = {m["id"] for m in self._read_json("data/maps.json").get("maps", [])}
            bad = [t for t in target_ids if t not in valid_maps]
            if bad:
                raise ValueError(f"Unknown map target_id(s): {bad}")
        elif target_type == "boss" and target_ids:
            valid_bosses = {b["id"] for b in self._read_json("data/bosses.json").get("bosses", [])}
            bad = [t for t in target_ids if t not in valid_bosses]
            if bad:
                raise ValueError(f"Unknown boss target_id(s): {bad}")

    def upload_audio_resource(
        self,
        source_file: str | Path,
        *,
        category: str = "bgm",
        korean_name: str,
        english_filename: str,
        audio_id: Optional[str] = None,
        target_type: str = "unassigned",
        target_ids: Any = None,
        description: str = "",
        volume: float = 0.8,
        loop: Optional[bool] = None,
        overwrite: bool = False,
        extra_fields: Optional[Dict[str, Any]] = None,
    ) -> Dict[str, Any]:
        if category not in AUDIO_CATEGORIES:
            raise ValueError(f"Unknown audio category '{category}'. Valid: {list(AUDIO_CATEGORIES.keys())}")
        src = Path(source_file)
        if not src.is_absolute():
            src = (self.root / src).resolve()
        if not src.exists() or not src.is_file():
            raise ValueError(f"Source audio file not found: {source_file}")
        src_ext = src.suffix.lower()
        if src_ext not in AUDIO_ALLOWED_EXTS:
            raise ValueError(f"Unsupported audio format '{src_ext}'. Allowed: {AUDIO_ALLOWED_EXTS}")

        kname = str(korean_name or "").strip()
        if not kname:
            raise ValueError("한글 곡명(korean_name)을 입력하세요.")

        clean_fname = self.sanitize_audio_filename(english_filename, default_ext=src_ext)
        aid = self.normalize_audio_id(audio_id if audio_id else Path(clean_fname).stem)
        tids = self.parse_target_ids(target_ids)
        tt = (target_type or "unassigned").strip().lower()
        if tt == "unassigned":
            tids = []
        self._validate_audio_targets(tt, tids)

        vol = max(0.0, min(1.0, float(volume)))
        is_loop = (category in ("bgm", "ambient")) if loop is None else bool(loop)

        subdir, _ = AUDIO_CATEGORIES[category]
        rel_path = f"{subdir}/{clean_fname}"
        dst = self.root / rel_path
        dst.parent.mkdir(parents=True, exist_ok=True)

        manifest = self.load_audio_manifest()
        tracks = manifest.setdefault("tracks", [])
        existing = next((t for t in tracks if t.get("id") == aid), None)
        if existing is not None and not overwrite:
            raise ValueError(f"Duplicate audio ID '{aid}'. Use --overwrite to replace.")
        if dst.exists() and dst.resolve() != src.resolve() and not overwrite:
            raise ValueError(f"Target audio file already exists: '{rel_path}'. Use --overwrite to replace.")

        if dst.resolve() != src.resolve():
            shutil.copy2(src, dst)

        rec = {
            "id": aid,
            "category": category,
            "korean_name": kname,
            "filename": clean_fname,
            "path": rel_path,
            "format": Path(clean_fname).suffix.lstrip(".").lower(),
            "volume": round(vol, 3),
            "loop": is_loop,
            "target_type": tt,
            "target_ids": tids,
            "description": str(description or "").strip(),
        }
        if extra_fields:
            for ek, ev in extra_fields.items():
                if ek not in rec and ev is not None and ev != "" and ev != {}:
                    rec[ek] = copy.deepcopy(ev)
        if existing is not None:
            existing.clear()
            existing.update(rec)
        else:
            tracks.append(rec)
        self.save_audio_manifest(manifest)
        return {"uploaded": True, "track": self._enrich_audio_track(rec)}

    def register_audio_resource(
        self,
        rel_path: str,
        *,
        category: Optional[str] = None,
        korean_name: str,
        english_filename: Optional[str] = None,
        audio_id: Optional[str] = None,
        target_type: str = "unassigned",
        target_ids: Any = None,
        description: str = "",
        volume: float = 0.8,
        loop: Optional[bool] = None,
        overwrite: bool = False,
        extra_fields: Optional[Dict[str, Any]] = None,
    ) -> Dict[str, Any]:
        norm_rel = str(rel_path).replace("\\", "/").lstrip("./")
        src = (self.root / norm_rel).resolve()
        if not src.exists() or not src.is_file():
            raise ValueError(f"Audio file not found under workspace: '{rel_path}'")

        # Infer category from path if omitted
        inferred_cat = category
        if not inferred_cat:
            for ck, (cdir, _) in AUDIO_CATEGORIES.items():
                if norm_rel.startswith(cdir + "/"):
                    inferred_cat = ck
                    break
            inferred_cat = inferred_cat or "bgm"
        if inferred_cat not in AUDIO_CATEGORIES:
            raise ValueError(f"Unknown audio category '{inferred_cat}'. Valid: {list(AUDIO_CATEGORIES.keys())}")

        target_fname = english_filename if english_filename else src.name
        clean_fname = self.sanitize_audio_filename(target_fname, default_ext=src.suffix.lower())
        subdir, _ = AUDIO_CATEGORIES[inferred_cat]
        dst_rel = f"{subdir}/{clean_fname}"
        dst = (self.root / dst_rel).resolve()
        dst.parent.mkdir(parents=True, exist_ok=True)

        if dst != src:
            if dst.exists() and not overwrite:
                raise ValueError(f"Cannot rename '{norm_rel}' -> '{dst_rel}': destination already exists.")
            src.rename(dst)

        return self.upload_audio_resource(
            dst,
            category=inferred_cat,
            korean_name=korean_name,
            english_filename=clean_fname,
            audio_id=audio_id,
            target_type=target_type,
            target_ids=target_ids,
            description=description,
            volume=volume,
            loop=loop,
            overwrite=overwrite,
        )

    def update_audio_resource(
        self,
        audio_id: str,
        *,
        category: Optional[str] = None,
        korean_name: Optional[str] = None,
        english_filename: Optional[str] = None,
        rename_file: bool = True,
        target_type: Optional[str] = None,
        target_ids: Any = None,
        description: Optional[str] = None,
        volume: Optional[float] = None,
        loop: Optional[bool] = None,
    ) -> Dict[str, Any]:
        manifest = self.load_audio_manifest()
        tracks = manifest.setdefault("tracks", [])
        tr = next((x for x in tracks if x.get("id") == audio_id), None)
        if tr is None:
            raise ValueError(f"Audio resource not found: '{audio_id}'")

        new_cat = category if category is not None else tr.get("category", "bgm")
        if new_cat not in AUDIO_CATEGORIES:
            raise ValueError(f"Unknown audio category '{new_cat}'. Valid: {list(AUDIO_CATEGORIES.keys())}")

        old_rel = str(tr.get("path", ""))
        old_full = (self.root / old_rel) if old_rel else None
        old_ext = Path(old_rel).suffix.lower() if old_rel else ".ogg"

        new_fname = tr.get("filename", Path(old_rel).name if old_rel else "")
        if english_filename is not None and str(english_filename).strip():
            new_fname = self.sanitize_audio_filename(english_filename, default_ext=old_ext or ".ogg")

        subdir, _ = AUDIO_CATEGORIES[new_cat]
        new_rel = f"{subdir}/{new_fname}"
        new_full = self.root / new_rel

        if new_rel != old_rel:
            # Ensure no other track claims the destination path
            if any(x.get("id") != audio_id and x.get("path") == new_rel for x in tracks):
                raise ValueError(f"Another audio track already uses path '{new_rel}'.")
            if rename_file and old_full and old_full.exists():
                if new_full.exists() and new_full.resolve() != old_full.resolve():
                    raise ValueError(f"Destination file already exists on disk: '{new_rel}'")
                new_full.parent.mkdir(parents=True, exist_ok=True)
                shutil.move(str(old_full), str(new_full))

        new_tt = str(target_type).strip().lower() if target_type is not None else str(tr.get("target_type", "unassigned"))
        new_tids = self.parse_target_ids(target_ids) if target_ids is not None else list(tr.get("target_ids", []))
        if new_tt == "unassigned":
            new_tids = []
        self._validate_audio_targets(new_tt, new_tids)

        tr["category"] = new_cat
        if korean_name is not None:
            kn = str(korean_name).strip()
            if not kn:
                raise ValueError("한글 곡명(korean_name)은 비울 수 없습니다.")
            tr["korean_name"] = kn
        tr["filename"] = new_fname
        tr["path"] = new_rel
        tr["format"] = Path(new_fname).suffix.lstrip(".").lower()
        tr["target_type"] = new_tt
        tr["target_ids"] = new_tids
        if description is not None:
            tr["description"] = str(description).strip()
        if volume is not None:
            tr["volume"] = round(max(0.0, min(1.0, float(volume))), 3)
        if loop is not None:
            tr["loop"] = bool(loop)

        self.save_audio_manifest(manifest)
        return {"updated": True, "renamed": new_rel != old_rel, "old_path": old_rel, "track": self._enrich_audio_track(tr)}

    def delete_audio_resource(self, audio_id: str, delete_file: bool = False) -> Dict[str, Any]:
        manifest = self.load_audio_manifest()
        tracks = manifest.setdefault("tracks", [])
        idx = next((i for i, x in enumerate(tracks) if x.get("id") == audio_id), None)
        if idx is None:
            raise ValueError(f"Audio resource not found: '{audio_id}'")
        removed = tracks.pop(idx)
        deleted_disk = False
        if delete_file and removed.get("path"):
            p = self.root / removed["path"]
            if p.exists() and p.is_file():
                p.unlink()
                deleted_disk = True
        self.save_audio_manifest(manifest)
        return {"deleted": audio_id, "deleted_file": deleted_disk, "path": removed.get("path", "")}

    def scan_unregistered_audio(self) -> List[Dict[str, Any]]:
        manifest = self.load_audio_manifest()
        known_paths = {str(t.get("path", "")).replace("\\", "/") for t in manifest.get("tracks", [])}
        found: List[Dict[str, Any]] = []
        if not self.music_dir.exists():
            return found
        for p in sorted(self.music_dir.rglob("*")):
            if not p.is_file():
                continue
            if p.suffix.lower() not in AUDIO_ALLOWED_EXTS:
                continue
            rel = p.relative_to(self.root).as_posix()
            if rel in known_paths:
                continue
            inferred_cat = "bgm"
            for ck, (cdir, _) in AUDIO_CATEGORIES.items():
                if rel.startswith(cdir + "/"):
                    inferred_cat = ck
                    break
            found.append({
                "path": rel,
                "filename": p.name,
                "category": inferred_cat,
                "ascii_safe": self.is_safe_ascii_filename(p.name),
                "file_size_bytes": int(p.stat().st_size),
                "file_size_mb": round(p.stat().st_size / (1024.0 * 1024.0), 2),
            })
        return found

    def verify_audio_resources(self) -> Dict[str, Any]:
        issues: List[str] = []
        if not self.audio_path.exists():
            return {"ok": True, "total_tracks": 0, "missing_count": 0, "issues": [], "unregistered": self.scan_unregistered_audio()}
        manifest = self.load_audio_manifest()
        tracks = manifest.get("tracks", [])
        maps = {m["id"] for m in self._read_json("data/maps.json").get("maps", [])}
        bosses = {b["id"] for b in self._read_json("data/bosses.json").get("bosses", [])}

        seen_ids: set = set()
        seen_paths: set = set()
        missing_count = 0
        for tr in tracks:
            aid = str(tr.get("id", "")).strip()
            cat = str(tr.get("category", "")).strip()
            fname = str(tr.get("filename", "")).strip()
            rel = str(tr.get("path", "")).strip()
            tt = str(tr.get("target_type", "unassigned")).strip()
            tids = tr.get("target_ids", [])

            if not aid:
                issues.append("[audio.json] Track is missing 'id'")
            elif aid in seen_ids:
                issues.append(f"[audio.json] Duplicate track id '{aid}'")
            seen_ids.add(aid)

            if cat not in AUDIO_CATEGORIES:
                issues.append(f"[audio.json] Track '{aid}' has invalid category '{cat}'")
            if not str(tr.get("korean_name", "")).strip():
                issues.append(f"[audio.json] Track '{aid}' is missing 'korean_name'")
            if not self.is_safe_ascii_filename(fname):
                issues.append(f"[audio.json] Track '{aid}' filename '{fname}' must be ASCII-safe")
            if not rel or not all(ord(c) < 128 for c in rel):
                issues.append(f"[audio.json] Track '{aid}' path '{rel}' must be ASCII-safe")
            if rel in seen_paths:
                issues.append(f"[audio.json] Duplicate path '{rel}' on track '{aid}'")
            seen_paths.add(rel)

            full = self.root / rel if rel else None
            if not full or not full.exists():
                missing_count += 1
                issues.append(f"[audio.json] Track '{aid}' missing audio file: '{rel}'")

            vol = tr.get("volume", 0.8)
            if not isinstance(vol, (int, float)) or vol < 0.0 or vol > 1.0:
                issues.append(f"[audio.json] Track '{aid}' volume must be within [0.0, 1.0]")

            if tt not in AUDIO_TARGET_TYPES:
                issues.append(f"[audio.json] Track '{aid}' invalid target_type '{tt}'")
            elif tt == "map":
                for tid in tids:
                    if tid not in maps:
                        issues.append(f"[audio.json] Track '{aid}' references unknown map target_id '{tid}'")
            elif tt == "boss":
                for tid in tids:
                    if tid not in bosses:
                        issues.append(f"[audio.json] Track '{aid}' references unknown boss target_id '{tid}'")

        unregistered = self.scan_unregistered_audio()
        # Validate dynamic BGM routing rules (data/audio.json -> routing[])
        monsters = {m["id"] for m in self._read_json("data/monsters.json").get("monsters", [])}
        routing = manifest.get("routing", [])
        seen_rule_ids: set = set()
        for rule in routing:
            rid = str(rule.get("id", "")).strip()
            if not rid:
                issues.append("[audio.json] Routing rule is missing 'id'")
            elif rid in seen_rule_ids:
                issues.append(f"[audio.json] Duplicate routing rule id '{rid}'")
            seen_rule_ids.add(rid)

            cond = str(rule.get("condition", "")).strip()
            if cond not in AUDIO_ROUTING_CONDITIONS:
                issues.append(f"[audio.json] Rule '{rid}' invalid condition '{cond}'")
            scr = str(rule.get("screen", "playing")).strip()
            if scr not in AUDIO_ROUTING_SCREENS:
                issues.append(f"[audio.json] Rule '{rid}' invalid screen '{scr}'")
            tid = str(rule.get("track_id", "")).strip()
            if tid and tid not in seen_ids:
                issues.append(f"[audio.json] Rule '{rid}' references unknown track_id '{tid}'")
            for mid in rule.get("map_ids", []) or []:
                if mid not in maps:
                    issues.append(f"[audio.json] Rule '{rid}' references unknown map_id '{mid}'")
            tmon = str(rule.get("target_monster_id", "")).strip()
            if tmon and tmon not in monsters and tmon not in bosses:
                issues.append(f"[audio.json] Rule '{rid}' references unknown target_monster_id '{tmon}'")
            tsec = rule.get("transition_sec", 0.0)
            if not isinstance(tsec, (int, float)) or tsec < 0.0 or tsec > 5.0:
                issues.append(f"[audio.json] Rule '{rid}' transition_sec must be within [0.0, 5.0]")

        return {
            "ok": len(issues) == 0,
            "total_tracks": len(tracks),
            "total_rules": len(routing),
            "missing_count": missing_count,
            "issues": issues,
            "unregistered": unregistered,
        }

    # --- Dynamic BGM State Routing CRUD (data/audio.json -> routing[]) ---

    def _enrich_audio_rule(self, rule: Dict[str, Any], track_by_id: Dict[str, Dict[str, Any]]) -> Dict[str, Any]:
        out = copy.deepcopy(rule)
        tid = str(out.get("track_id", "") or "")
        tr = track_by_id.get(tid)
        out["track_korean_name"] = tr.get("korean_name", tid) if tr else ("(무음)" if not tid else f"(누락: {tid})")
        out["track_filename"] = tr.get("filename", "") if tr else ""
        out["condition_label"] = AUDIO_ROUTING_CONDITIONS.get(out.get("condition", ""), out.get("condition", ""))
        return out

    def list_audio_routing_rules(self) -> List[Dict[str, Any]]:
        manifest = self.load_audio_manifest()
        track_by_id = {t.get("id", ""): t for t in manifest.get("tracks", [])}
        rules = sorted(manifest.get("routing", []), key=lambda r: -int(r.get("priority", 50)))
        return [self._enrich_audio_rule(r, track_by_id) for r in rules]

    def get_audio_routing_rule(self, rule_id: str) -> Dict[str, Any]:
        manifest = self.load_audio_manifest()
        track_by_id = {t.get("id", ""): t for t in manifest.get("tracks", [])}
        hit = next((r for r in manifest.get("routing", []) if r.get("id") == rule_id), None)
        if hit is None:
            raise ValueError(f"Audio routing rule not found: '{rule_id}'")
        return self._enrich_audio_rule(hit, track_by_id)

    def upsert_audio_routing_rule(
        self,
        rule_id: str,
        *,
        track_id: Optional[str] = None,
        label: Optional[str] = None,
        condition: Optional[str] = None,
        priority: Optional[int] = None,
        screen: Optional[str] = None,
        map_ids: Any = None,
        world_flag: Optional[str] = None,
        target_monster_id: Optional[str] = None,
        transition_sec: Optional[float] = None,
        enabled: Optional[bool] = None,
        description: Optional[str] = None,
    ) -> Dict[str, Any]:
        rid = self.normalize_audio_id(rule_id)
        manifest = self.load_audio_manifest()
        tracks = manifest.get("tracks", [])
        track_by_id = {t.get("id", ""): t for t in tracks}
        rules = manifest.setdefault("routing", [])
        existing = next((r for r in rules if r.get("id") == rid), None)

        rec = copy.deepcopy(existing) if existing is not None else {
            "id": rid,
            "label": rid,
            "priority": 50,
            "condition": "map_default",
            "screen": "playing",
            "map_ids": [],
            "world_flag": "",
            "target_monster_id": "",
            "track_id": "",
            "transition_sec": 0.0,
            "enabled": True,
            "description": "",
        }

        if label is not None:
            rec["label"] = str(label).strip() or rid
        if condition is not None:
            cond = str(condition).strip()
            if cond not in AUDIO_ROUTING_CONDITIONS:
                raise ValueError(f"Invalid condition '{cond}'. Valid: {list(AUDIO_ROUTING_CONDITIONS.keys())}")
            rec["condition"] = cond
        if priority is not None:
            rec["priority"] = int(priority)
        if screen is not None:
            scr = str(screen).strip()
            if scr not in AUDIO_ROUTING_SCREENS:
                raise ValueError(f"Invalid screen '{scr}'. Valid: {AUDIO_ROUTING_SCREENS}")
            rec["screen"] = scr
        if map_ids is not None:
            mids = self.parse_target_ids(map_ids)
            if mids:
                valid_maps = {m["id"] for m in self._read_json("data/maps.json").get("maps", [])}
                bad = [m for m in mids if m not in valid_maps]
                if bad:
                    raise ValueError(f"Unknown map_id(s): {bad}")
            rec["map_ids"] = mids
        if world_flag is not None:
            rec["world_flag"] = str(world_flag).strip()
        if target_monster_id is not None:
            tmon = str(target_monster_id).strip()
            if tmon:
                valid_mons = {m["id"] for m in self._read_json("data/monsters.json").get("monsters", [])}
                valid_bosses = {b["id"] for b in self._read_json("data/bosses.json").get("bosses", [])}
                if tmon not in valid_mons and tmon not in valid_bosses:
                    raise ValueError(f"Unknown target_monster_id '{tmon}'")
            rec["target_monster_id"] = tmon
        if track_id is not None:
            tid = str(track_id).strip()
            if tid and tid not in track_by_id:
                raise ValueError(f"Unknown track_id '{tid}'. Registered tracks: {list(track_by_id.keys())}")
            rec["track_id"] = tid
        if transition_sec is not None:
            rec["transition_sec"] = round(max(0.0, min(5.0, float(transition_sec))), 3)
        if enabled is not None:
            rec["enabled"] = bool(enabled)
        if description is not None:
            rec["description"] = str(description).strip()

        if existing is not None:
            existing.clear()
            existing.update(rec)
        else:
            rules.append(rec)
        rules.sort(key=lambda r: -int(r.get("priority", 50)))
        self.save_audio_manifest(manifest)
        return {"saved": True, "created": existing is None, "rule": self._enrich_audio_rule(rec, track_by_id)}

    def delete_audio_routing_rule(self, rule_id: str) -> Dict[str, Any]:
        manifest = self.load_audio_manifest()
        rules = manifest.setdefault("routing", [])
        idx = next((i for i, r in enumerate(rules) if r.get("id") == rule_id), None)
        if idx is None:
            raise ValueError(f"Audio routing rule not found: '{rule_id}'")
        rules.pop(idx)
        self.save_audio_manifest(manifest)
        return {"deleted_rule": rule_id}

    # --- Cross-Project Audio Schema Contract Export & Handoff Bundle Import ---

    def export_audio_contract(self, out_dir: str = "contracts/audio") -> Dict[str, Any]:
        """Export live audio_context.json snapshot alongside schema contract files for external audio pipelines."""
        target_dir = Path(out_dir)
        if not target_dir.is_absolute():
            target_dir = (self.root / target_dir).resolve()
        target_dir.mkdir(parents=True, exist_ok=True)

        audio_manifest = self.load_audio_manifest()
        tracks = audio_manifest.get("tracks", [])
        routing = audio_manifest.get("routing", [])
        maps_list = self._read_json("data/maps.json").get("maps", [])
        bosses_list = self._read_json("data/bosses.json").get("bosses", [])
        monsters_list = self._read_json("data/monsters.json").get("monsters", [])
        quests_list = self._read_json("data/quests.json").get("quests", [])

        # Determine which maps, bosses, and states already have a BGM assigned (via routing[] or tracks[] metadata)
        covered_maps: set = set()
        covered_bosses: set = set()
        covered_states: set = set()

        for tr in tracks:
            if tr.get("category") != "bgm":
                continue
            tt = tr.get("target_type", "unassigned")
            tids = tr.get("target_ids", []) or []
            if tt == "map":
                covered_maps.update(tids)
            elif tt == "boss":
                covered_bosses.update(tids)
            elif tt == "state":
                covered_states.update(tids)

        for rule in routing:
            if not rule.get("enabled", True) or not str(rule.get("track_id", "")).strip():
                continue
            cond = rule.get("condition", "")
            for mid in (rule.get("map_ids") or []):
                covered_maps.add(mid)
            if cond == "boss_active" and rule.get("target_monster_id"):
                covered_bosses.add(rule["target_monster_id"])
            if cond == "screen":
                scr = rule.get("screen", "")
                if scr and scr != "any":
                    covered_states.add(scr)

        # Collect known world flags across quests & routing rules
        world_flags: set = set()
        for q in quests_list:
            for fk in ("on_accept_world_flag", "on_complete_world_flag", "required_world_flag"):
                fv = str(q.get(fk, "") or "").strip()
                if fv:
                    world_flags.add(fv)
        for rule in routing:
            fv = str(rule.get("world_flag", "") or "").strip()
            if fv:
                world_flags.add(fv)

        maps_ctx = []
        missing_map_bgm_ids = []
        for m in maps_list:
            mid = m["id"]
            has_bgm = mid in covered_maps
            if not has_bgm:
                missing_map_bgm_ids.append(mid)
            maps_ctx.append({
                "id": mid,
                "name": m.get("name", mid),
                "type": m.get("type", "field"),
                "expected_level": m.get("expected_level", 1),
                "has_bgm": has_bgm,
            })

        bosses_ctx = []
        missing_boss_bgm_ids = []
        for b in bosses_list:
            bid = b["id"]
            has_bgm = bid in covered_bosses
            if not has_bgm:
                missing_boss_bgm_ids.append(bid)
            bosses_ctx.append({
                "id": bid,
                "name": b.get("name", bid),
                "has_bgm": has_bgm,
            })

        named_monsters_ctx = [
            {"id": m["id"], "name": m.get("name", m["id"]), "ai_role": m.get("ai_role", "")}
            for m in monsters_list
            if m.get("is_named") or m.get("ai_role") == "captain"
        ]

        states_ctx = [
            {"id": sid, "label": lbl, "has_bgm": sid in covered_states}
            for sid, lbl in AUDIO_STATE_TARGETS
        ]

        context_doc = {
            "contract_version": AUDIO_CONTRACT_VERSION,
            "schema_version": int(audio_manifest.get("version", 1)),
            "generated_from": self.root.name,
            "valid_categories": list(AUDIO_CATEGORIES.keys()),
            "category_dirs": {k: v[0] for k, v in AUDIO_CATEGORIES.items()},
            "allowed_extensions": list(AUDIO_ALLOWED_EXTS),
            "valid_target_types": list(AUDIO_TARGET_TYPES.keys()),
            "valid_state_ids": [sid for sid, _ in AUDIO_STATE_TARGETS],
            "valid_routing_conditions": list(AUDIO_ROUTING_CONDITIONS.keys()),
            "valid_routing_screens": list(AUDIO_ROUTING_SCREENS),
            "known_world_flags": sorted(world_flags),
            "maps": maps_ctx,
            "missing_map_bgm_ids": missing_map_bgm_ids,
            "bosses": bosses_ctx,
            "missing_boss_bgm_ids": missing_boss_bgm_ids,
            "named_monsters": named_monsters_ctx,
            "states": states_ctx,
            "existing_track_ids": [t.get("id", "") for t in tracks if t.get("id")],
            "existing_filenames": [t.get("filename", "") for t in tracks if t.get("filename")],
            "existing_routing_ids": [r.get("id", "") for r in routing if r.get("id")],
        }

        ctx_path = target_dir / "audio_context.json"
        self._write_json(ctx_path, context_doc)

        contract_md = target_dir / "audio_schema_contract.md"
        schema_json = target_dir / "audio.schema.json"
        return {
            "ok": True,
            "contract_version": AUDIO_CONTRACT_VERSION,
            "out_dir": str(target_dir),
            "context_path": str(ctx_path),
            "contract_md_exists": contract_md.exists(),
            "schema_json_exists": schema_json.exists(),
            "map_count": len(maps_ctx),
            "missing_map_bgm_count": len(missing_map_bgm_ids),
            "boss_count": len(bosses_ctx),
            "missing_boss_bgm_count": len(missing_boss_bgm_ids),
            "existing_track_count": len(context_doc["existing_track_ids"]),
        }

    # --- GameAudioForge Bridge Config, Request Queue (gaf_batch_v1) & Inbox ---

    def get_audio_bridge_config(self) -> Dict[str, Any]:
        default_cfg = {
            "peer_name": "GameAudioForge",
            "peer_inbox_dir": "",
            "local_inbox_dir": "audio_inbox",
            "default_model_id": "stabilityai/stable-audio-open-1.0",
        }
        if not self.audio_bridge_path.exists():
            return default_cfg
        try:
            raw = self._read_json(self.audio_bridge_path)
            if isinstance(raw, dict):
                default_cfg.update(raw)
        except Exception:
            pass
        return default_cfg

    def set_audio_bridge_config(
        self,
        *,
        peer_inbox_dir: Optional[str] = None,
        local_inbox_dir: Optional[str] = None,
        peer_name: Optional[str] = None,
        default_model_id: Optional[str] = None,
    ) -> Dict[str, Any]:
        cfg = self.get_audio_bridge_config()
        if peer_inbox_dir is not None:
            cfg["peer_inbox_dir"] = str(peer_inbox_dir).strip()
        if local_inbox_dir is not None:
            cfg["local_inbox_dir"] = str(local_inbox_dir).strip() or "audio_inbox"
        if peer_name is not None:
            cfg["peer_name"] = str(peer_name).strip() or "GameAudioForge"
        if default_model_id is not None:
            cfg["default_model_id"] = str(default_model_id).strip() or "stabilityai/stable-audio-open-1.0"
        self._write_json(self.audio_bridge_path, cfg)
        return {"saved": str(self.audio_bridge_path), "bridge": cfg}

    def load_audio_requests(self) -> Dict[str, Any]:
        if not self.audio_requests_path.exists():
            return {
                "schema_version": "jangbaek_audio_requests_v1",
                "default_model_id": "stabilityai/stable-audio-open-1.0",
                "requests": [],
            }
        raw = self._read_json(self.audio_requests_path)
        if not isinstance(raw, dict):
            raw = {}
        raw.setdefault("schema_version", "jangbaek_audio_requests_v1")
        raw.setdefault("default_model_id", "stabilityai/stable-audio-open-1.0")
        raw.setdefault("requests", [])
        return raw

    def save_audio_requests(self, doc: Dict[str, Any]) -> Dict[str, Any]:
        self._write_json(self.audio_requests_path, doc)
        return {"saved": "data/audio_requests.json", "request_count": len(doc.get("requests", []))}

    def list_audio_requests(self, status: str = "all") -> List[Dict[str, Any]]:
        doc = self.load_audio_requests()
        rows = doc.get("requests", [])
        if status and status != "all":
            rows = [r for r in rows if r.get("status", "pending") == status]
        return rows

    def get_audio_request(self, req_or_job_id: str) -> Dict[str, Any]:
        doc = self.load_audio_requests()
        key = str(req_or_job_id or "").strip()
        hit = next(
            (r for r in doc.get("requests", []) if r.get("request_id") == key or r.get("id") == key),
            None,
        )
        if hit is None:
            raise ValueError(f"Audio request not found: '{req_or_job_id}'")
        return copy.deepcopy(hit)

    def delete_audio_request(self, req_or_job_id: str) -> Dict[str, Any]:
        doc = self.load_audio_requests()
        reqs = doc.setdefault("requests", [])
        key = str(req_or_job_id or "").strip()
        idx = next((i for i, r in enumerate(reqs) if r.get("request_id") == key or r.get("id") == key), None)
        if idx is None:
            raise ValueError(f"Audio request not found: '{req_or_job_id}'")
        removed = reqs.pop(idx)
        self.save_audio_requests(doc)
        return {"deleted": True, "request_id": removed.get("request_id"), "id": removed.get("id")}

    def update_audio_request(
        self,
        request_id: str,
        *,
        job_id: Optional[str] = None,
        name: Optional[str] = None,
        category: Optional[str] = None,
        prompt: Optional[str] = None,
        status: Optional[str] = None,
        duration_sec: Optional[float] = None,
        bpm: Optional[int] = None,
        volume: Optional[float] = None,
        loop: Optional[bool] = None,
        crossfade_sec: Optional[float] = None,
        variant_of: Optional[str] = None,
        pitch_min: Optional[float] = None,
        pitch_max: Optional[float] = None,
        cooldown_sec: Optional[float] = None,
        max_voices: Optional[int] = None,
        target_lufs: Optional[float] = None,
        seed: Optional[int] = None,
        steps: Optional[int] = None,
        cfg_scale: Optional[float] = None,
        target_type: Optional[str] = None,
        target_ids: Any = None,
        notes: Optional[str] = None,
    ) -> Dict[str, Any]:
        doc = self.load_audio_requests()
        reqs = doc.setdefault("requests", [])
        key = str(request_id or "").strip()
        rec = next((r for r in reqs if r.get("request_id") == key or r.get("id") == key), None)
        if rec is None:
            raise ValueError(f"Audio request not found: '{request_id}'")

        if job_id is not None:
            rec["id"] = self.normalize_audio_id(job_id)
        if name is not None:
            kn = str(name).strip()
            if not kn:
                raise ValueError("한글 곡명/효과음명(name)은 비울 수 없습니다.")
            rec["name"] = kn
        if category is not None:
            gc = str(category).strip().lower()
            if gc == "ambient":
                gc = "ambience"
            if gc not in ("bgm", "sfx", "ui", "ambience"):
                raise ValueError(f"Invalid category '{gc}'. Valid: bgm, sfx, ui, ambience")
            rec["category"] = gc
        if prompt is not None:
            ps = str(prompt).strip()
            if not ps:
                raise ValueError("생성 프롬프트(prompt)는 비울 수 없습니다.")
            rec["prompt"] = ps
        if status is not None:
            st = str(status).strip().lower()
            if st not in ("pending", "sent", "completed"):
                raise ValueError(f"Invalid status '{st}'. Valid: pending, sent, completed")
            rec["status"] = st
        if duration_sec is not None:
            rec["duration_sec"] = float(duration_sec)
        if bpm is not None:
            if int(bpm) > 0:
                rec["bpm"] = int(bpm)
            else:
                rec.pop("bpm", None)
        if volume is not None:
            rec["volume"] = round(max(0.0, min(1.0, float(volume))), 3)
        if loop is not None:
            rec["loop"] = bool(loop)
        if crossfade_sec is not None:
            rec["crossfade_sec"] = float(crossfade_sec)
        if variant_of is not None:
            vo = str(variant_of).strip()
            if vo:
                rec["variant_of"] = self.normalize_audio_id(vo)
            else:
                rec.pop("variant_of", None)
        if pitch_min is not None:
            rec["pitch_min"] = float(pitch_min)
        if pitch_max is not None:
            rec["pitch_max"] = float(pitch_max)
        if cooldown_sec is not None:
            rec["cooldown_sec"] = float(cooldown_sec)
        if max_voices is not None:
            rec["max_voices"] = int(max_voices)
        if target_lufs is not None:
            rec["target_lufs"] = float(target_lufs)
        if seed is not None:
            rec["seed"] = int(seed)
        if steps is not None:
            rec["steps"] = int(steps)
        if cfg_scale is not None:
            rec["cfg_scale"] = float(cfg_scale)

        new_tt = str(target_type).strip().lower() if target_type is not None else str(rec.get("target_type", "unassigned"))
        new_tids = self.parse_target_ids(target_ids) if target_ids is not None else list(rec.get("target_ids", []))
        if new_tt == "unassigned":
            new_tids = []
        self._validate_audio_targets(new_tt, new_tids)
        rec["target_type"] = new_tt
        rec["target_ids"] = new_tids

        if notes is not None:
            rec["notes"] = str(notes).strip()

        rec["updated_at"] = now_iso()
        self.save_audio_requests(doc)
        return {"updated": True, "request": copy.deepcopy(rec)}

    def build_gaf_batch_doc(
        self,
        *,
        model_id: Optional[str] = None,
        status: str = "pending",
        request_ids: Any = None,
    ) -> Tuple[Dict[str, Any], List[Dict[str, Any]]]:
        doc = self.load_audio_requests()
        bridge = self.get_audio_bridge_config()
        all_reqs = doc.get("requests", [])

        filter_ids = set(self.parse_target_ids(request_ids)) if request_ids else None
        selected: List[Dict[str, Any]] = []
        for r in all_reqs:
            if filter_ids is not None:
                if r.get("request_id") not in filter_ids and r.get("id") not in filter_ids:
                    continue
            elif status and status != "all" and r.get("status", "pending") != status:
                continue
            selected.append(r)

        gaf_jobs: List[Dict[str, Any]] = []
        gaf_allowed_keys = (
            "id", "name", "category", "variant_of", "prompt", "duration_sec",
            "bpm", "volume", "loop", "crossfade_sec", "pitch_min", "pitch_max",
            "cooldown_sec", "max_voices", "target_lufs", "seed", "steps", "cfg_scale",
        )
        for r in selected:
            is_bgm_like = r.get("category", "bgm") in ("bgm", "ambience")
            job: Dict[str, Any] = {}
            for k in gaf_allowed_keys:
                if k not in r or r[k] is None or r[k] == "":
                    continue
                if is_bgm_like and k in ("variant_of", "pitch_min", "pitch_max", "cooldown_sec", "max_voices"):
                    continue
                if not is_bgm_like and k in ("bpm", "loop", "crossfade_sec"):
                    continue
                job[k] = r[k]
            gaf_jobs.append(job)

        batch_doc = {
            "schema_version": "gaf_batch_v1",
            "model_id": model_id or doc.get("default_model_id") or bridge.get("default_model_id") or "stabilityai/stable-audio-open-1.0",
            "jobs": gaf_jobs,
        }
        return batch_doc, selected

    def _next_audio_request_id(self, requests: List[Dict[str, Any]]) -> str:
        max_num = 0
        for r in requests:
            m = re.match(r"^AUD-(\d+)$", str(r.get("request_id", "")).strip())
            if m:
                max_num = max(max_num, int(m.group(1)))
        return f"AUD-{max_num + 1:03d}"

    def add_audio_request(
        self,
        *,
        job_id: str,
        name: str,
        category: str,
        prompt: str,
        duration_sec: Optional[float] = None,
        bpm: Optional[int] = None,
        volume: Optional[float] = None,
        loop: Optional[bool] = None,
        crossfade_sec: Optional[float] = None,
        variant_of: Optional[str] = None,
        pitch_min: Optional[float] = None,
        pitch_max: Optional[float] = None,
        cooldown_sec: Optional[float] = None,
        max_voices: Optional[int] = None,
        target_lufs: Optional[float] = None,
        seed: Optional[int] = None,
        steps: Optional[int] = None,
        cfg_scale: Optional[float] = None,
        target_type: str = "unassigned",
        target_ids: Any = None,
        notes: str = "",
        overwrite: bool = False,
    ) -> Dict[str, Any]:
        gaf_cat = str(category or "bgm").strip().lower()
        if gaf_cat not in ("bgm", "sfx", "ui", "ambience", "ambient"):
            raise ValueError(f"Invalid GameAudioForge category '{gaf_cat}'. Valid: bgm, sfx, ui, ambience")
        if gaf_cat == "ambient":
            gaf_cat = "ambience"

        aid = self.normalize_audio_id(job_id)
        kname = str(name or "").strip()
        if not kname:
            raise ValueError("한글 곡명/효과음명(name)을 입력하세요.")
        prompt_str = str(prompt or "").strip()
        if not prompt_str:
            raise ValueError("생성 프롬프트(prompt)를 입력하세요.")

        tt = str(target_type or ("ui" if gaf_cat == "ui" else "unassigned")).strip().lower()
        tids = self.parse_target_ids(target_ids)
        if tt == "unassigned":
            tids = []
        self._validate_audio_targets(tt, tids)

        doc = self.load_audio_requests()
        reqs = doc.setdefault("requests", [])
        existing = next((r for r in reqs if r.get("id") == aid and r.get("status") != "completed"), None)
        if existing is not None and not overwrite:
            raise ValueError(f"Active audio request for id '{aid}' already exists ({existing.get('request_id')}). Use --overwrite.")

        is_bgm_like = gaf_cat in ("bgm", "ambience")
        rec: Dict[str, Any] = {
            "request_id": existing["request_id"] if existing else self._next_audio_request_id(reqs),
            "status": "pending",
            "created_at": now_iso(),
            "id": aid,
            "name": kname,
            "category": gaf_cat,
            "prompt": prompt_str,
            "duration_sec": float(duration_sec if duration_sec is not None else (30.0 if is_bgm_like else 1.2)),
            "volume": round(max(0.0, min(1.0, float(volume if volume is not None else 0.85))), 3),
            "target_lufs": float(target_lufs if target_lufs is not None else (-16.0 if is_bgm_like else -14.0)),
            "seed": int(seed if seed is not None else (1000 + len(reqs) + 1)),
            "steps": int(steps if steps is not None else (100 if is_bgm_like else 85)),
            "cfg_scale": float(cfg_scale if cfg_scale is not None else 7.0),
            "target_type": tt,
            "target_ids": tids,
            "notes": str(notes or "").strip(),
        }
        if is_bgm_like:
            rec["loop"] = True if loop is None else bool(loop)
            rec["crossfade_sec"] = float(crossfade_sec if crossfade_sec is not None else 1.5)
            if bpm is not None:
                rec["bpm"] = int(bpm)
        else:
            if variant_of:
                rec["variant_of"] = self.normalize_audio_id(variant_of)
            rec["pitch_min"] = float(pitch_min if pitch_min is not None else 0.94)
            rec["pitch_max"] = float(pitch_max if pitch_max is not None else 1.06)
            rec["cooldown_sec"] = float(cooldown_sec if cooldown_sec is not None else 0.06)
            rec["max_voices"] = int(max_voices if max_voices is not None else 4)

        if existing is not None:
            existing.clear()
            existing.update(rec)
        else:
            reqs.append(rec)
        self.save_audio_requests(doc)
        return {"added": True, "request": rec}

    def export_gaf_batch(
        self,
        *,
        out_path: Optional[Union[str, Path]] = None,
        model_id: Optional[str] = None,
        status: str = "pending",
        request_ids: Any = None,
        mark_sent: bool = False,
    ) -> Dict[str, Any]:
        """Export queued audio requests in exact GameAudioForge `gaf_batch_v1` JSON format."""
        doc = self.load_audio_requests()
        bridge = self.get_audio_bridge_config()
        batch_doc, selected = self.build_gaf_batch_doc(model_id=model_id, status=status, request_ids=request_ids)

        if not selected:
            raise ValueError(f"No audio requests matched export filter (status='{status}', ids={request_ids}).")

        # Determine destination path: explicit --out > bridge peer_inbox_dir > contracts/audio/jangbaek_gaf_batch.json
        if out_path:
            dst = Path(out_path)
            if not dst.is_absolute():
                dst = (self.root / dst).resolve()
            if dst.exists() and dst.is_dir():
                dst = dst / "jangbaek_gaf_batch.json"
            elif not dst.suffix:
                dst.mkdir(parents=True, exist_ok=True)
                dst = dst / "jangbaek_gaf_batch.json"
        elif bridge.get("peer_inbox_dir"):
            pdir = Path(bridge["peer_inbox_dir"])
            pdir.mkdir(parents=True, exist_ok=True)
            dst = pdir / "jangbaek_gaf_batch.json"
        else:
            dst = (self.root / "contracts" / "audio" / "jangbaek_gaf_batch.json").resolve()

        self._write_json(dst, batch_doc)

        if mark_sent:
            sel_ids = {r.get("request_id") for r in selected}
            ts = now_iso()
            for r in doc.get("requests", []):
                if r.get("request_id") in sel_ids and r.get("status") == "pending":
                    r["status"] = "sent"
                    r["sent_at"] = ts
            self.save_audio_requests(doc)

        return {
            "ok": True,
            "schema_version": "gaf_batch_v1",
            "out_path": str(dst),
            "job_count": len(batch_doc["jobs"]),
            "request_ids": [r.get("request_id") for r in selected],
            "marked_sent": bool(mark_sent),
        }

    def _discover_bundle_manifest(self, bundle_dir: Path, manifest_file: Optional[str]) -> Path:
        if manifest_file and manifest_file != "auto":
            mpath = Path(manifest_file)
            if not mpath.is_absolute():
                mpath = bundle_dir / manifest_file
            if not mpath.exists() or not mpath.is_file():
                raise FileNotFoundError(f"Bundle manifest not found: '{mpath}'")
            return mpath
        for rel_cand in ("data/audio.json", "export_tracks.json", "audio.json"):
            cand = bundle_dir / rel_cand
            if cand.exists() and cand.is_file():
                return cand
        raise FileNotFoundError(
            f"No bundle manifest found in '{bundle_dir}' (checked data/audio.json, export_tracks.json, audio.json)."
        )

    def _resolve_bundle_audio_file(self, bundle_dir: Path, category: str, filename: str, rel_path: str = "") -> Optional[Path]:
        candidates: List[Path] = []
        if rel_path:
            norm_rp = str(rel_path).replace("\\", "/").lstrip("./")
            candidates.append(bundle_dir / norm_rp)
        # Native GameAudioForge layout: assets/audio/{bgm,sfx}/<filename>
        gaf_sub = "bgm" if category in ("bgm", "ambient") else "sfx"
        candidates.append(bundle_dir / "assets" / "audio" / gaf_sub / filename)
        candidates.append(bundle_dir / "assets" / "audio" / category / filename)
        candidates.append(bundle_dir / category / filename)
        candidates.append(bundle_dir / gaf_sub / filename)
        candidates.append(bundle_dir / filename)
        subdir, _ = AUDIO_CATEGORIES[category]
        candidates.append(bundle_dir / subdir / filename)
        for cand in candidates:
            if cand.exists() and cand.is_file():
                return cand
        return None

    def _find_bundle_audio_by_stem(self, bundle_dir: Path, category: str, stem: str) -> Optional[Path]:
        for ext in AUDIO_ALLOWED_EXTS:
            hit = self._resolve_bundle_audio_file(bundle_dir, category, f"{stem}{ext}")
            if hit is not None:
                return hit
        return None

    def _adapt_external_audio_manifest(
        self,
        raw: Any,
        bundle_dir: Path,
        req_by_id: Dict[str, Dict[str, Any]],
    ) -> Tuple[str, str, List[Dict[str, Any]], List[Dict[str, Any]]]:
        """Adapt jangbaek_audio_v1 (GameAudioForge export), gaf_batch_v1, or export_tracks.json into unified records."""
        if isinstance(raw, list):
            return ("export_tracks_array", AUDIO_CONTRACT_VERSION, raw, [])
        if not isinstance(raw, dict):
            raise ValueError("Bundle manifest must be a JSON object or JSON array of tracks.")

        sv = str(raw.get("schema_version", "") or "").strip()

        # --- Format A: Native GameAudioForge Export (`jangbaek_audio_v1`) ---
        if sv == "jangbaek_audio_v1":
            tracks_out: List[Dict[str, Any]] = []
            bindings = raw.get("bindings") or {}
            map_bind_rev: Dict[str, List[str]] = {}
            for mid, tid in (bindings.get("maps") or {}).items():
                map_bind_rev.setdefault(str(tid), []).append(str(mid))
            state_bind_rev: Dict[str, List[str]] = {}
            for sid, tid in (bindings.get("states") or {}).items():
                state_bind_rev.setdefault(str(tid), []).append(str(sid))

            # 1) BGM / Ambience entries
            for item in (raw.get("bgm") or []):
                if not isinstance(item, dict):
                    continue
                tid = str(item.get("id", "")).strip()
                bus = str(item.get("bus", item.get("category", "bgm")) or "bgm").strip().lower()
                cat = "ambient" if bus in ("ambience", "ambient") else "bgm"
                rel_p = str(item.get("path", item.get("file", "")) or "").strip().replace("\\", "/")
                if not rel_p and isinstance(item.get("variants"), list) and item["variants"]:
                    rel_p = str(item["variants"][0]).strip().replace("\\", "/")
                fname = Path(rel_p).name if rel_p else ""
                if not fname and tid:
                    found = self._find_bundle_audio_by_stem(bundle_dir, cat, tid)
                    fname = found.name if found else f"{tid}.ogg"

                req = req_by_id.get(tid, {})
                tt = str(req.get("target_type", "unassigned") or "unassigned")
                tids = list(req.get("target_ids", []) or [])
                if tid in map_bind_rev:
                    tt, tids = "map", map_bind_rev[tid]
                elif tid in state_bind_rev:
                    tt, tids = "state", state_bind_rev[tid]

                extra: Dict[str, Any] = {}
                for k in ("bus", "bpm", "crossfade_sec", "meta"):
                    if k in item and item[k] is not None:
                        extra[k] = item[k]
                desc = str(item.get("description", "") or req.get("notes", "") or "").strip()
                if not desc and isinstance(item.get("meta"), dict):
                    src_tag = item["meta"].get("source", "")
                    if src_tag:
                        desc = f"GameAudioForge 생성 ({src_tag})"

                tracks_out.append({
                    "id": tid,
                    "category": cat,
                    "korean_name": str(item.get("name", item.get("korean_name", tid)) or tid).strip(),
                    "filename": fname,
                    "path": rel_p,
                    "volume": float(item.get("volume", 0.8)),
                    "loop": bool(item.get("loop", True)),
                    "target_type": tt,
                    "target_ids": tids,
                    "description": desc,
                    "extra_fields": extra,
                    "matched_request_ids": [req["request_id"]] if req.get("request_id") else [],
                })

            # 2) SFX / UI entries (supports multi-variant expansion, preserving variant_of & playback params)
            for item in (raw.get("sfx") or []):
                if not isinstance(item, dict):
                    continue
                group_id = str(item.get("id", "")).strip()
                bus = str(item.get("bus", "sfx") or "sfx").strip().lower()
                variants = item.get("variants") or []
                if isinstance(variants, str):
                    variants = [variants]
                if not variants:
                    rel_p = str(item.get("path", item.get("file", "")) or "").strip()
                    if rel_p:
                        variants = [rel_p]
                    elif group_id:
                        found = self._find_bundle_audio_by_stem(bundle_dir, "sfx", group_id)
                        if found:
                            variants = [found.name]

                for v_idx, v_path in enumerate(variants):
                    rel_p = str(v_path).strip().replace("\\", "/")
                    fname = Path(rel_p).name
                    stem = Path(fname).stem
                    tid = group_id if (len(variants) == 1 and group_id) else stem

                    req = req_by_id.get(tid) or req_by_id.get(group_id) or {}
                    default_tt = "ui" if bus == "ui" else "combat"
                    tt = str(req.get("target_type", "") or "").strip() or default_tt
                    if tt == "unassigned":
                        tt = default_tt
                    tids = list(req.get("target_ids", []) or [])
                    if not tids and group_id:
                        tids = [group_id]

                    kname = str(item.get("name", item.get("korean_name", tid)) or tid).strip()
                    if len(variants) > 1 and not re.search(r"\d+$", kname):
                        kname = f"{kname} #{v_idx + 1}"

                    extra = {
                        "bus": bus,
                        "variant_of": group_id if (group_id and group_id != tid) else (group_id if len(variants) > 1 else ""),
                        "pitch_min": item.get("pitch_min"),
                        "pitch_max": item.get("pitch_max"),
                        "cooldown_sec": item.get("cooldown_sec"),
                        "max_voices": item.get("max_voices"),
                        "meta": item.get("meta"),
                    }
                    desc = str(item.get("description", "") or req.get("notes", "") or "").strip()
                    if not desc and isinstance(item.get("meta"), dict):
                        src_tag = item["meta"].get("source", "")
                        lufs = item["meta"].get("lufs")
                        desc = f"GameAudioForge 생성 ({src_tag}, {lufs} LUFS)" if lufs is not None else f"GameAudioForge 생성 ({src_tag})"

                    tracks_out.append({
                        "id": tid,
                        "category": "sfx",
                        "korean_name": kname,
                        "filename": fname,
                        "path": rel_p,
                        "volume": float(item.get("volume", 0.85)),
                        "loop": False,
                        "target_type": tt,
                        "target_ids": tids,
                        "description": desc,
                        "extra_fields": extra,
                        "matched_request_ids": [req["request_id"]] if req.get("request_id") else [],
                    })

            return ("jangbaek_audio_v1", sv, tracks_out, [])

        # --- Format B: Direct GameAudioForge Batch Spec (`gaf_batch_v1`) ---
        if sv == "gaf_batch_v1":
            tracks_out = []
            for job in (raw.get("jobs") or []):
                if not isinstance(job, dict):
                    continue
                tid = str(job.get("id", "")).strip()
                raw_cat = str(job.get("category", "bgm") or "bgm").strip().lower()
                if raw_cat == "ui":
                    cat, bus, default_tt = "sfx", "ui", "ui"
                elif raw_cat in ("ambience", "ambient"):
                    cat, bus, default_tt = "ambient", "ambience", "unassigned"
                elif raw_cat == "sfx":
                    cat, bus, default_tt = "sfx", "sfx", "combat"
                else:
                    cat, bus, default_tt = "bgm", "bgm", "unassigned"

                found = self._find_bundle_audio_by_stem(bundle_dir, cat, tid)
                fname = found.name if found else f"{tid}.{'ogg' if cat in ('bgm', 'ambient') else 'wav'}"
                req = req_by_id.get(tid, {})
                tt = str(req.get("target_type", "") or "").strip() or default_tt
                tids = list(req.get("target_ids", []) or [])
                if not tids and tt in ("ui", "combat") and tid:
                    tids = [str(job.get("variant_of") or tid)]

                extra = {
                    "bus": bus,
                    "variant_of": job.get("variant_of"),
                    "pitch_min": job.get("pitch_min"),
                    "pitch_max": job.get("pitch_max"),
                    "cooldown_sec": job.get("cooldown_sec"),
                    "max_voices": job.get("max_voices"),
                    "bpm": job.get("bpm"),
                    "crossfade_sec": job.get("crossfade_sec"),
                    "meta": {"source": raw.get("model_id", "gaf_batch_v1"), "lufs": job.get("target_lufs")},
                }
                tracks_out.append({
                    "id": tid,
                    "category": cat,
                    "korean_name": str(job.get("name", tid) or tid).strip(),
                    "filename": fname,
                    "path": "",
                    "volume": float(job.get("volume", 0.8)),
                    "loop": bool(job.get("loop", cat in ("bgm", "ambient"))),
                    "target_type": tt,
                    "target_ids": tids,
                    "description": str(req.get("notes", "") or job.get("prompt", "") or "").strip()[:160],
                    "extra_fields": extra,
                    "matched_request_ids": [req["request_id"]] if req.get("request_id") else [],
                })
            return ("gaf_batch_v1", sv, tracks_out, [])

        # --- Format C: Standard `export_tracks.json` (Contract v1.0) ---
        cver = AUDIO_CONTRACT_VERSION
        if "contract_version" in raw and raw["contract_version"]:
            cver = str(raw["contract_version"]).strip()
            major = cver.split(".")[0]
            expected_major = AUDIO_CONTRACT_VERSION.split(".")[0]
            if major != expected_major:
                raise ValueError(
                    f"Incompatible contract_version '{cver}' (expected {expected_major}.x)"
                )
        in_tracks = raw.get("tracks", [])
        in_rules = raw.get("routing", [])
        if not isinstance(in_tracks, list) or not isinstance(in_rules, list):
            raise ValueError("Bundle 'tracks' and 'routing' must be JSON arrays.")
        return ("export_tracks_v1", cver, in_tracks, in_rules)

    def import_audio_bundle(
        self,
        bundle_dir: Union[str, Path],
        *,
        manifest_file: Optional[str] = None,
        overwrite: bool = False,
        dry_run: bool = False,
        refresh_contract: bool = True,
    ) -> Dict[str, Any]:
        """Validate and batch-import GameAudioForge (`jangbaek_audio_v1` / `gaf_batch_v1`) or `export_tracks.json` bundles."""
        bdir = Path(bundle_dir).resolve()
        if not bdir.exists() or not bdir.is_dir():
            raise FileNotFoundError(f"Audio bundle directory not found: '{bundle_dir}'")

        mpath = self._discover_bundle_manifest(bdir, manifest_file)
        raw = json.loads(mpath.read_text(encoding="utf-8"))

        req_doc = self.load_audio_requests()
        req_by_id: Dict[str, Dict[str, Any]] = {}
        for r in req_doc.get("requests", []):
            if r.get("status") != "completed":
                if r.get("id"):
                    req_by_id[str(r["id"])] = r
                if r.get("request_id"):
                    req_by_id[str(r["request_id"])] = r

        detected_format, bundle_contract_ver, in_tracks, in_rules = self._adapt_external_audio_manifest(raw, bdir, req_by_id)
        if not in_tracks and not in_rules:
            raise ValueError(f"Bundle manifest '{mpath}' ({detected_format}) contains no tracks or routing rules to import.")

        # --- Atomic Pre-Flight Validation (zero disk mutation until all entries pass) ---
        existing_manifest = self.load_audio_manifest()
        existing_track_ids = {t.get("id", "") for t in existing_manifest.get("tracks", [])}
        valid_maps = {m["id"] for m in self._read_json("data/maps.json").get("maps", [])}
        valid_bosses = {b["id"] for b in self._read_json("data/bosses.json").get("bosses", [])}
        valid_monsters = {m["id"] for m in self._read_json("data/monsters.json").get("monsters", [])}

        errors: List[str] = []
        planned_tracks: List[Dict[str, Any]] = []
        planned_track_ids: set = set()
        planned_paths: set = set()
        matched_req_ids: set = set()

        for idx, tr in enumerate(in_tracks):
            tag = f"tracks[{idx}]"
            if not isinstance(tr, dict):
                errors.append(f"{tag}: must be a JSON object")
                continue

            cat = str(tr.get("category", "bgm")).strip().lower()
            if cat == "ui":
                cat = "sfx"
            elif cat == "ambience":
                cat = "ambient"
            if cat not in AUDIO_CATEGORIES:
                errors.append(f"{tag}: invalid category '{cat}' (valid: {list(AUDIO_CATEGORIES.keys())})")
                continue

            kname = str(tr.get("korean_name", tr.get("name", ""))).strip()
            if not kname:
                errors.append(f"{tag}: missing required non-empty 'korean_name'")

            raw_fname = str(tr.get("filename", "")).strip()
            raw_rel = str(tr.get("path", "")).strip().replace("\\", "/")
            if not raw_fname and raw_rel:
                raw_fname = Path(raw_rel).name
            if not raw_fname:
                errors.append(f"{tag}: missing required 'filename'")
                continue

            try:
                src_ext = Path(raw_fname).suffix.lower() or ".ogg"
                clean_fname = self.sanitize_audio_filename(raw_fname, default_ext=src_ext)
            except ValueError as ve:
                errors.append(f"{tag}: {ve}")
                continue

            raw_id = str(tr.get("id", "")).strip() or Path(clean_fname).stem
            try:
                aid = self.normalize_audio_id(raw_id)
            except ValueError as ve:
                errors.append(f"{tag}: {ve}")
                continue

            if aid in planned_track_ids:
                errors.append(f"{tag}: duplicate track id '{aid}' inside bundle")
            if aid in existing_track_ids and not overwrite:
                errors.append(f"{tag}: track id '{aid}' already exists in data/audio.json (use --overwrite)")

            subdir, _ = AUDIO_CATEGORIES[cat]
            dst_rel = f"{subdir}/{clean_fname}"
            if dst_rel in planned_paths:
                errors.append(f"{tag}: duplicate target path '{dst_rel}' inside bundle")

            src_file = self._resolve_bundle_audio_file(bdir, cat, raw_fname, raw_rel)
            if src_file is None:
                errors.append(f"{tag} ('{aid}'): audio file '{raw_fname}' not found in bundle '{bdir}'")
                continue
            if src_file.suffix.lower() not in AUDIO_ALLOWED_EXTS:
                errors.append(f"{tag} ('{aid}'): unsupported file extension '{src_file.suffix}'")
            dst_full = (self.root / dst_rel).resolve()
            if dst_full.exists() and dst_full != src_file.resolve() and not overwrite:
                errors.append(f"{tag}: target audio file '{dst_rel}' already exists on disk (use --overwrite)")

            tt = str(tr.get("target_type", "unassigned") or "unassigned").strip().lower()
            tids = self.parse_target_ids(tr.get("target_ids", []))
            if tt == "unassigned":
                tids = []
            try:
                self._validate_audio_targets(tt, tids)
            except ValueError as ve:
                errors.append(f"{tag} ('{aid}'): {ve}")

            vol = tr.get("volume", 0.8)
            if not isinstance(vol, (int, float)) or vol < 0.0 or vol > 1.0:
                errors.append(f"{tag} ('{aid}'): volume must be in [0.0, 1.0]")
                vol = 0.8

            loop_val = tr.get("loop", None)
            if loop_val is not None and not isinstance(loop_val, bool):
                errors.append(f"{tag} ('{aid}'): 'loop' must be boolean")
                loop_val = None

            for mrid in (tr.get("matched_request_ids") or []):
                matched_req_ids.add(str(mrid))
            if tr.get("request_id"):
                matched_req_ids.add(str(tr["request_id"]))
            if aid in req_by_id and req_by_id[aid].get("request_id"):
                matched_req_ids.add(str(req_by_id[aid]["request_id"]))

            extra_fields = dict(tr.get("extra_fields") or {})
            for ek in ("variant_of", "bus", "pitch_min", "pitch_max", "cooldown_sec", "max_voices", "bpm", "crossfade_sec", "meta"):
                if ek in tr and tr[ek] is not None and ek not in extra_fields:
                    extra_fields[ek] = tr[ek]

            planned_track_ids.add(aid)
            planned_paths.add(dst_rel)
            planned_tracks.append({
                "id": aid,
                "category": cat,
                "korean_name": kname,
                "filename": clean_fname,
                "source_file": str(src_file),
                "target_path": dst_rel,
                "target_type": tt,
                "target_ids": tids,
                "description": str(tr.get("description", "") or "").strip(),
                "volume": float(vol),
                "loop": loop_val,
                "extra_fields": extra_fields,
                "action": "overwrite" if aid in existing_track_ids else "create",
            })

        all_known_track_ids = existing_track_ids | planned_track_ids
        planned_rules: List[Dict[str, Any]] = []
        seen_bundle_rule_ids: set = set()
        for idx, rule in enumerate(in_rules):
            tag = f"routing[{idx}]"
            if not isinstance(rule, dict):
                errors.append(f"{tag}: must be a JSON object")
                continue
            raw_rid = str(rule.get("id", "")).strip()
            if not raw_rid:
                errors.append(f"{tag}: missing required 'id'")
                continue
            try:
                rid = self.normalize_audio_id(raw_rid)
            except ValueError as ve:
                errors.append(f"{tag}: {ve}")
                continue
            if rid in seen_bundle_rule_ids:
                errors.append(f"{tag}: duplicate rule id '{rid}' inside bundle")
            seen_bundle_rule_ids.add(rid)

            cond = str(rule.get("condition", "map_default")).strip()
            if cond not in AUDIO_ROUTING_CONDITIONS:
                errors.append(f"{tag} ('{rid}'): invalid condition '{cond}'")
            scr = str(rule.get("screen", "playing")).strip()
            if scr not in AUDIO_ROUTING_SCREENS:
                errors.append(f"{tag} ('{rid}'): invalid screen '{scr}'")
            tid = str(rule.get("track_id", "")).strip()
            if tid and tid not in all_known_track_ids:
                errors.append(f"{tag} ('{rid}'): references unknown track_id '{tid}'")
            mids = self.parse_target_ids(rule.get("map_ids", []))
            bad_maps = [m for m in mids if m not in valid_maps]
            if bad_maps:
                errors.append(f"{tag} ('{rid}'): unknown map_ids {bad_maps}")
            tmon = str(rule.get("target_monster_id", "") or "").strip()
            if tmon and tmon not in valid_monsters and tmon not in valid_bosses:
                errors.append(f"{tag} ('{rid}'): unknown target_monster_id '{tmon}'")
            tsec = rule.get("transition_sec", 0.0)
            if not isinstance(tsec, (int, float)) or tsec < 0.0 or tsec > 5.0:
                errors.append(f"{tag} ('{rid}'): transition_sec must be within [0.0, 5.0]")
                tsec = 0.0
            prio = rule.get("priority", 50)
            if not isinstance(prio, int):
                errors.append(f"{tag} ('{rid}'): priority must be an integer")
                prio = 50

            planned_rules.append({
                "id": rid,
                "label": str(rule.get("label", rid) or rid).strip(),
                "priority": prio,
                "condition": cond,
                "screen": scr,
                "map_ids": mids,
                "world_flag": str(rule.get("world_flag", "") or "").strip(),
                "target_monster_id": tmon,
                "track_id": tid,
                "transition_sec": float(tsec),
                "enabled": bool(rule.get("enabled", True)),
                "description": str(rule.get("description", "") or "").strip(),
            })

        if errors:
            raise ValueError("Audio bundle pre-flight validation failed:\n - " + "\n - ".join(errors))

        if dry_run:
            return {
                "ok": True,
                "dry_run": True,
                "detected_format": detected_format,
                "contract_version": bundle_contract_ver,
                "bundle_dir": str(bdir),
                "manifest_file": str(mpath),
                "tracks_count": len(planned_tracks),
                "rules_count": len(planned_rules),
                "matched_request_ids": sorted(matched_req_ids),
                "tracks_planned": planned_tracks,
                "rules_planned": planned_rules,
            }

        imported_tracks: List[Dict[str, Any]] = []
        for pt in planned_tracks:
            res = self.upload_audio_resource(
                pt["source_file"],
                category=pt["category"],
                korean_name=pt["korean_name"],
                english_filename=pt["filename"],
                audio_id=pt["id"],
                target_type=pt["target_type"],
                target_ids=pt["target_ids"],
                description=pt["description"],
                volume=pt["volume"],
                loop=pt["loop"],
                overwrite=overwrite,
                extra_fields=pt.get("extra_fields"),
            )
            imported_tracks.append(res["track"])

        imported_rules: List[Dict[str, Any]] = []
        for pr in planned_rules:
            res = self.upsert_audio_routing_rule(
                pr["id"],
                track_id=pr["track_id"],
                label=pr["label"],
                condition=pr["condition"],
                priority=pr["priority"],
                screen=pr["screen"],
                map_ids=pr["map_ids"],
                world_flag=pr["world_flag"],
                target_monster_id=pr["target_monster_id"],
                transition_sec=pr["transition_sec"],
                enabled=pr["enabled"],
                description=pr["description"],
            )
            imported_rules.append(res["rule"])

        # Mark fulfilled requests in data/audio_requests.json as completed
        completed_req_ids: List[str] = []
        if matched_req_ids:
            ts = now_iso()
            changed_req = False
            for r in req_doc.get("requests", []):
                if r.get("request_id") in matched_req_ids and r.get("status") != "completed":
                    r["status"] = "completed"
                    r["completed_at"] = ts
                    completed_req_ids.append(r["request_id"])
                    changed_req = True
            if changed_req:
                self.save_audio_requests(req_doc)

        verify_res = self.verify_audio_resources()
        contract_refreshed = False
        if refresh_contract and (self.root / "contracts" / "audio").exists():
            self.export_audio_contract()
            contract_refreshed = True

        return {
            "ok": verify_res["ok"],
            "dry_run": False,
            "detected_format": detected_format,
            "contract_version": bundle_contract_ver,
            "bundle_dir": str(bdir),
            "manifest_file": str(mpath),
            "imported_tracks_count": len(imported_tracks),
            "imported_rules_count": len(imported_rules),
            "completed_request_ids": completed_req_ids,
            "imported_tracks": imported_tracks,
            "imported_rules": imported_rules,
            "contract_refreshed": contract_refreshed,
            "verify": verify_res,
        }

    def list_audio_inbox(self) -> List[Dict[str, Any]]:
        """List pending GameAudioForge handoff bundles waiting under audio_inbox/."""
        bridge = self.get_audio_bridge_config()
        inbox = Path(bridge.get("local_inbox_dir") or "audio_inbox")
        if not inbox.is_absolute():
            inbox = (self.root / inbox).resolve()
        if not inbox.exists():
            return []

        found: List[Dict[str, Any]] = []

        def _probe(batch_name: str, folder: Path) -> None:
            for rel_m in ("data/audio.json", "export_tracks.json", "audio.json"):
                mp = folder / rel_m
                if mp.exists() and mp.is_file():
                    fmt = "unknown"
                    try:
                        d = json.loads(mp.read_text(encoding="utf-8"))
                        if isinstance(d, dict):
                            fmt = str(d.get("schema_version") or d.get("contract_version") or "export_tracks_v1")
                        elif isinstance(d, list):
                            fmt = "export_tracks_array"
                    except Exception:
                        fmt = "invalid_json"
                    found.append({
                        "batch": batch_name,
                        "dir": str(folder),
                        "manifest": str(mp),
                        "format": fmt,
                    })
                    break

        # 1) Check root audio_inbox/ itself (when GameAudioForge exports straight to audio_inbox/)
        _probe("(root)", inbox)
        # 2) Check sub-folders (ignoring _imported archive)
        for child in sorted(inbox.iterdir()):
            if not child.is_dir() or child.name.startswith("_") or child.name in ("data", "assets"):
                continue
            _probe(child.name, child)
        return found

    def import_audio_inbox(
        self,
        *,
        batch: Optional[str] = None,
        overwrite: bool = False,
        dry_run: bool = False,
        archive: bool = True,
    ) -> Dict[str, Any]:
        """Import one or all pending bundles from audio_inbox/ and archive processed folders into audio_inbox/_imported/."""
        pending = self.list_audio_inbox()
        if batch:
            pending = [p for p in pending if p["batch"] == batch]
        if not pending:
            raise FileNotFoundError(
                f"No pending audio bundles found in audio_inbox/ (batch={batch or 'all'})."
            )

        bridge = self.get_audio_bridge_config()
        inbox_root = Path(bridge.get("local_inbox_dir") or "audio_inbox")
        if not inbox_root.is_absolute():
            inbox_root = (self.root / inbox_root).resolve()

        results: List[Dict[str, Any]] = []
        for entry in pending:
            res = self.import_audio_bundle(
                entry["dir"],
                manifest_file=entry["manifest"],
                overwrite=overwrite,
                dry_run=dry_run,
            )
            archived_to = ""
            if not dry_run and archive and res.get("ok"):
                arch_root = inbox_root / "_imported"
                arch_root.mkdir(parents=True, exist_ok=True)
                stamp = datetime.datetime.now().strftime("%Y%m%d_%H%M%S")
                if entry["batch"] == "(root)":
                    dst = arch_root / f"root_{stamp}"
                    dst.mkdir(parents=True, exist_ok=True)
                    for subname in ("data", "assets", "export_tracks.json", "audio.json"):
                        sp = inbox_root / subname
                        if sp.exists():
                            shutil.move(str(sp), str(dst / subname))
                    archived_to = str(dst)
                else:
                    dst = arch_root / f"{entry['batch']}_{stamp}"
                    shutil.move(entry["dir"], str(dst))
                    archived_to = str(dst)
            res["batch"] = entry["batch"]
            res["archived_to"] = archived_to
            results.append(res)

        return {
            "ok": all(r.get("ok", False) for r in results),
            "dry_run": dry_run,
            "processed_batches": len(results),
            "results": results,
        }
