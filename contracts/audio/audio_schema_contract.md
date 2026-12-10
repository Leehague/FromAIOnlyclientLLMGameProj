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

## 4. GameAudioForge 양방향 교환 규격 (`gaf_batch_v1` 발송 ↔ `jangbaek_audio_v1` 수신)

### 4.1 게임 프로젝트 → GameAudioForge (요구사항 발송: `gaf_batch_v1`)
- 게임 프로젝트의 요청 큐 `data/audio_requests.json`에서 `audio req-export-gaf` 명령으로 `GameAudioForge`가 바로 실행할 수 있는 `gaf_batch_v1` JSON을 생성해 지정된 `GameAudioForge` 수신 폴더(`.audio_bridge.json`의 `peer_inbox_dir` 또는 `--out`)로 내보낸다.
- 게임 쪽 메타(`target_type`, `target_ids`, `notes`)는 `data/audio_requests.json`에 보관해 두고, 추후 음원이 돌아올 때 `id` 매칭으로 자동 재부착 + `completed` 처리한다.

### 4.2 GameAudioForge → 게임 프로젝트 (결과물 납품: `jangbaek_audio_v1` / `export_tracks.json`)
`GameAudioForge`의 내보내기 타깃 폴더를 `<장백비록 루트>/audio_inbox/<batch_name>/` (또는 `audio_inbox/`)로 지정하면 아래와 같은 구조로 납품된다:

```text
audio_inbox/batch_01/
├── data/
│   └── audio.json                     # schema_version: "jangbaek_audio_v1"
└── assets/audio/
    ├── bgm/
    │   └── bgm_title.ogg              # bgm / ambience 항목
    └── sfx/
        ├── sfx_sword_slash_01.wav     # sfx / ui 항목 (variants[] 다중 변주 지원)
        ├── sfx_sword_slash_02.wav
        └── sfx_ui_click.wav
```

> `audio import-bundle` / `audio inbox-import`는 **`jangbaek_audio_v1`**, **`gaf_batch_v1`**, **`export_tracks.json`** 3종을 모두 자동 감지하며, `jangbaek_audio_v1`의 다중 `variants[]` 확장(`variant_of` 보존), `bus: "ui"` → `category: "sfx"` + `target_type: "ui"` 매핑, `pitch_min/max`·`cooldown_sec`·`max_voices`·`meta` 보존, `assets/music/{bgm,sfx,ambient}/` 정규 배치까지 일괄 처리한다.

---

## 5. 게임 프로젝트 CLI 연동 명령어

```powershell
# 0. GameAudioForge 수신 폴더 경로 1회 등록 (.audio_bridge.json, .gitignore)
python tools/designer_tool.py audio bridge-set --peer-dir C:\Users\...\GameAudioForge\inbox\jangbaek --json

# 1. 게임 프로젝트 최신 맵/보스/미배정 목록을 contracts/audio/audio_context.json으로 내보내기
python tools/designer_tool.py audio export-contract --json

# 2. 제작 요청 등록 (data/audio_requests.json) 및 GameAudioForge용 gaf_batch_v1 발송
python tools/designer_tool.py audio req-add --id bgm_pocheon_ridge --name "축석령의 바람" --category bgm --prompt "peaceful Korean mountain pass daegeum flute" --duration 30 --bpm 88 --target-type map --targets map_pocheon --json
python tools/designer_tool.py audio req-export-gaf --mark-sent --json

# 3. GameAudioForge 납품물(audio_inbox/) 확인 · 사전검증(dry-run) · 일괄 반입(완료 처리 + _imported/ 보관)
python tools/designer_tool.py audio inbox-list --json
python tools/designer_tool.py audio inbox-import --dry-run --json
python tools/designer_tool.py audio inbox-import --json

# (임의 폴더 직접 반입 시 — jangbaek_audio_v1 / gaf_batch_v1 / export_tracks.json 자동 감지)
python tools/designer_tool.py audio import-bundle --dir C:\path\to\bundle --dry-run --json
python tools/designer_tool.py audio import-bundle --dir C:\path\to\bundle --json

# 4. 전체 무결성 검증
python tools/designer_tool.py audio verify --json
python tools/designer_tool.py validate --json
```
