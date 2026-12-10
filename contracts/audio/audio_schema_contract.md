# 오디오 데이터 스키마 계약 문서 (Audio Data Schema Contract v1.0)

> **계약 버전 (`contract_version`)**: `1.0` | **스키마 버전 (`schema_version`)**: `1`  
> **단일 진실 공급원 (SSOT)**: 《장백비록: 낙향 무관과 청운도사》 게임 프로젝트 (`contracts/audio/`)  
> **소비처**: C++17 `DataManager::LoadAudioConfig()` / `AudioManager` (`raylib 5.5` + `miniaudio`) / `tools/designer_tool.py` / `tools/pack_release.py`  
> **동반 파일**: [audio.schema.json](audio.schema.json) (기계 검증용 JSON Schema Draft 2020-12) · [audio_context.json](audio_context.json) (현재 맵/보스/상태/기존 트랙 실시간 스냅샷)

---

## 1. 계약 목적 및 핵심 원칙

1. **완전 데이터 드리븐**: 게임 C++ 엔진은 오디오 파일 경로를 하드코딩하지 않으며, 오직 `data/audio.json`만 읽어 스트림을 프리로드(`LoadMusicStreamFromMemory`)하고 우선순위 규칙에 따라 분기 재생한다.
2. **영문 ASCII 파일명 + 한글 메타데이터 분리**: Windows/Git/VFS(`AssetPackVfs` FNV-1a 해시) 호환을 위해 실제 파일명(`filename`, `path`)과 식별자(`id`)는 **영문 소문자 snake_case ASCII**만 허용하며, 표기용 곡명은 `korean_name`에 별도 기록한다.
3. **무지연 전환(Zero-Delay Switching) 보장**: `bgm`/`ambient` 트랙은 초기화 시 메모리에 프리로드되므로 `transition_sec: 0.0` 설정 시 디스크 I/O 없이 1프레임 내 즉시 전환된다. 따라서 BGM은 용량이 가벼운 **OGG Vorbis** 인코딩을 권장한다.
4. **원본 마스터와 런타임 에셋 분리**: 무압축 원본 `.wav` 마스터는 로컬 전용 `musicsrc/`(`.gitignore` 제외)에 보관하고, 게임 프로젝트 `assets/music/**`에는 배포 규격으로 변환된 파일만 반입한다.
5. **단방향 동기화 규칙**: 외부 음원 생성 프로젝트는 `contracts/audio/` 3종 파일을 읽기 전용으로 동기화해 참조하며, 계약 자체는 오직 게임 프로젝트에서만 개정한다.

---

## 2. 디렉토리 배치 및 음원 파일 기술 규격

### 2.1 카테고리별 고정 경로 (`AUDIO_CATEGORIES`)
| `category` | 필수 저장 디렉토리 | 용도 | 기본 `loop` | 런타임 처리 |
| :--- | :--- | :--- | :---: | :--- |
| `"bgm"` | `assets/music/bgm/<filename>` | 지역·전투·잠입·보스 배경음악 | `true` | `AudioManager` 프리로드 스트림 풀 |
| `"ambient"` | `assets/music/ambient/<filename>` | 바람·강물·산속 환경음 | `true` | `AudioManager` 프리로드 스트림 풀 |
| `"sfx"` | `assets/music/sfx/<filename>` | 검격·도술·UI·피격·루팅 효과음 | `false` | `data/audio.json` 카탈로그 등록 & 추후 `Sound` 풀 연동 |

### 2.2 파일명 및 오디오 인코딩 규격
- **허용 확장자**: `.ogg`, `.wav`, `.mp3`, `.flac`
- **파일명 패턴**: `^[a-z0-9][a-z0-9_-]*\.(ogg|wav|mp3|flac)$` (공백·한글·특수문자 금지)
  - 권장 접두어: `bgm_<지역/테마>.ogg`, `amb_<환경>.ogg`, `sfx_<도메인>_<동작>.wav` (또는 `.ogg`)
- **`id` 패턴**: `^[a-z0-9][a-z0-9_-]*$` (`tracks[]` 내 전역 고유, 파일명 확장자 제거본과 일치 권장)

| 항목 | BGM / Ambient (권장) | SFX (권장) |
| :--- | :--- | :--- |
| 포맷 | **OGG Vorbis** (`.ogg`, Quality 5~6 / ~160~192 kbps) | **PCM 16-bit WAV** (`.wav`) 또는 **OGG** |
| 샘플레이트 | `44100 Hz` | `44100 Hz` |
| 채널 | Stereo (2ch) | Mono (1ch) 또는 Stereo |
| 라우드니스 | `-16 ~ -14 LUFS` (True Peak <= `-1.0 dBTP`) | `-12 ~ -10 LUFS` (True Peak <= `-1.0 dBTP`) |
| 루프 / 트림 | 앞뒤 무음 제거, 끝→처음 자연스러운 심리스 루프 | 앞단 무음 `0ms` 트림 (즉시 어택) |

---

## 3. `data/audio.json` JSON 스키마 명세 (`version: 1`)

### 3.1 `defaults` 객체
| 필드 | 타입 | 범위 | 기본값 | 설명 |
| :--- | :--- | :---: | :---: | :--- |
| `master_volume` | `number` | `0.0 ~ 1.0` | `0.8` | 마스터 볼륨 |
| `bgm_volume` | `number` | `0.0 ~ 1.0` | `0.7` | BGM 채널 배율 |
| `sfx_volume` | `number` | `0.0 ~ 1.0` | `0.85` | SFX 채널 배율 |
| `bgm_fade_sec` | `number` | `0.0 ~ 5.0` | `0.0` | 기본 BGM 전환 시간(초) |

### 3.2 `tracks[]` 항목 스키마 (`AudioTrackSpec`)
| 필드 | 타입 | 필수 | 제약 / 기본값 | 설명 |
| :--- | :--- | :---: | :--- | :--- |
| `id` | `string` | **O** | `^[a-z0-9][a-z0-9_-]*$` | 고유 트랙 ID (`routing[].track_id` 참조 대상) |
| `category` | `string` | **O** | `"bgm"` \| `"sfx"` \| `"ambient"` | 리소스 대분류 |
| `korean_name` | `string` | **O** | 비어 있지 않은 UTF-8 | 한글 곡명 / 효과음명 |
| `filename` | `string` | **O** | ASCII 파일명 (확장자 포함) | 순수 파일명 (예: `"bgm_pocheon_ridge.ogg"`) |
| `path` | `string` | 선택(납품 시 자동 생성 가능) | `assets/music/<category>/<filename>` | 워크스페이스 기준 상대 경로 (`/` 구분자) |
| `format` | `string` | 선택(납품 시 자동 추출 가능) | `"ogg"` \| `"wav"` \| `"mp3"` \| `"flac"` | 소문자 확장자 |
| `volume` | `number` | O | `0.0 ~ 1.0` (기본 `0.8`) | 트랙 개별 정규화 음량 |
| `loop` | `boolean` | O | `bgm`/`ambient`=`true`, `sfx`=`false` | 반복 재생 여부 |
| `target_type` | `string` | O | `unassigned` \| `map` \| `state` \| `boss` \| `combat` \| `cutscene` \| `ui` | 용도 분류 및 자동 폴백 기준 |
| `target_ids` | `array<string>` | O | `target_type=="unassigned"` 시 `[]` | 적용 대상 ID 목록 (`audio_context.json` 유효 ID 참조) |
| `description` | `string` | O | UTF-8 (기본 `""`) | 분위기·악기 구성·연출 메모 |

### 3.3 `routing[]` 항목 스키마 (`AudioRoutingRuleSpec`)
> `priority` 내림차순으로 평가하며, 최초 일치 규칙 1개가 선택된다. 일치 규칙이 없으면 `tracks[].target_type` (`boss` → `map` → `state`) 메타데이터를 자동 폴백으로 평가한다.

| 필드 | 타입 | 필수 | 제약 / 기본값 | 설명 |
| :--- | :--- | :---: | :--- | :--- |
| `id` | `string` | **O** | `^[a-z0-9][a-z0-9_-]*$` | 고유 분기 규칙 ID |
| `label` | `string` | O | UTF-8 | 한글 규칙명 |
| `priority` | `integer` | **O** | `0 ~ 200` 권장 (높을수록 우선) | 우선순위 |
| `condition` | `string` | **O** | `captain_alerted` \| `guard_chasing` \| `world_flag` \| `world_flag_absent` \| `boss_active` \| `map_default` \| `screen` | 발동 조건 |
| `screen` | `string` | O | `playing` \| `title` \| `gameover` \| `victory` \| `any` (기본 `playing`) | 화면 상태 필터 |
| `map_ids` | `array<string>` | O | 빈 배열 `[]` = 전체 맵 | 제한할 맵 ID 목록 |
| `world_flag` | `string` | 조건부 | `world_flag`/`world_flag_absent` 시 필수 | 검사할 월드 플래그 |
| `target_monster_id` | `string` | 선택 | 빈 문자열 `""` = 무관 | `captain_alerted`/`boss_active` 대상 ID |
| `track_id` | `string` | **O** | `tracks[]`에 존재하는 `id` (무음은 `""`) | 재생할 트랙 ID |
| `transition_sec` | `number` | O | `0.0 ~ 5.0` (기본 `0.0`) | `0.0` = 무지연 즉시 전환, `> 0.0` = 크로스페이드(초) |
| `enabled` | `boolean` | O | 기본 `true` | 활성화 여부 |
| `description` | `string` | O | UTF-8 | 규칙 메모 |

---

## 4. 외부 음원 생성 프로젝트 납품 번들 규격 (`export_tracks.json`)

음원 생성 프로젝트는 납품 디렉토리(예: `exports/batch_01/`)에 아래와 같이 음원 파일과 `export_tracks.json`을 함께 배치한다.

```text
exports/batch_01/
├── export_tracks.json
├── bgm/
│   └── bgm_pocheon_ridge.ogg
└── sfx/
    └── sfx_sword_slash_01.wav
```

> `audio import-bundle`은 번들 폴더 내부에서 `<path>`, `<category>/<filename>`, `<filename>` 순서로 음원 파일을 자동 탐색하므로, 평탄 구조(`exports/batch_01/bgm_pocheon_ridge.ogg`)와 카테고리 하위 폴더 구조(`exports/batch_01/bgm/bgm_pocheon_ridge.ogg`)를 모두 지원한다.

### `export_tracks.json` 예시
```json
{
  "contract_version": "1.0",
  "tracks": [
    {
      "id": "bgm_pocheon_ridge",
      "category": "bgm",
      "korean_name": "축석령의 바람",
      "filename": "bgm_pocheon_ridge.ogg",
      "volume": 0.8,
      "loop": true,
      "target_type": "map",
      "target_ids": ["map_pocheon"],
      "description": "포천 축석령 산길의 고즈넉하면서도 긴장감 있는 대금·거문고 필드 테마"
    }
  ],
  "routing": [
    {
      "id": "pocheon_default",
      "label": "포천 축석령 기본 BGM",
      "priority": 45,
      "condition": "map_default",
      "screen": "playing",
      "map_ids": ["map_pocheon"],
      "world_flag": "",
      "target_monster_id": "",
      "track_id": "bgm_pocheon_ridge",
      "transition_sec": 0.25,
      "enabled": true,
      "description": "포천 축석령 진입 시 기본 필드 BGM"
    }
  ]
}
```

---

## 5. 게임 프로젝트 CLI 연동 명령어

```powershell
# 1. 게임 프로젝트의 최신 맵/보스/트랙/미배정 목록을 contracts/audio/audio_context.json으로 내보내기
python tools/designer_tool.py audio export-contract --json

# 2. 외부 음원 생성 프로젝트의 납품 번들 사전 검증 (실제 복사/저장 없이 dry-run)
python tools/designer_tool.py audio import-bundle --dir C:\path\to\exports\batch_01 --dry-run --json

# 3. 납품 번들 일괄 반입 (assets/music/** 복사 + data/audio.json 병합 + audio verify + audio_context.json 자동 갱신)
python tools/designer_tool.py audio import-bundle --dir C:\path\to\exports\batch_01 --json

# 4. 덮어쓰기(기존 트랙/파일 교체) 필요 시
python tools/designer_tool.py audio import-bundle --dir C:\path\to\exports\batch_01 --overwrite --json

# 5. 전체 무결성 검증
python tools/designer_tool.py audio verify --json
python tools/designer_tool.py validate --json
```
