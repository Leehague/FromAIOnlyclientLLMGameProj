# 기획자용 통합 툴 기능 목록 및 CLI 레퍼런스 (`tools/designer_tool.py`)

이 문서는 《잿빛 왕관의 연대기》 기획자용 툴에 구현된 **모든 기능(UI + CLI 공통)**의 전체 목록과 CLI 실행 규격을 정의합니다.  
UI(`tools/designer_ui.py`)와 CLI(`tools/designer_tool.py`)는 동일한 코어 모듈(`tools/designer_core.py`)을 호출하므로 동작과 데이터 포맷이 100% 일치합니다.

---

## 0. 실행 진입점 및 공통 옵션
* **데스크톱 UI 실행**:
  ```powershell
  python tools/designer_tool.py ui
  # 또는 원클릭 실행 스크립트
  powershell -ExecutionPolicy Bypass -File launch_designer_tool.ps1
  ```
* **CLI 실행 기본 형식**:
  ```powershell
  python tools/designer_tool.py [--root <경로>] <카테고리> <서브커맨드> [옵션] [--json]
  ```
  * 모든 CLI 명령은 `--json` 플래그를 지원합니다. (LLM 자동화 및 스크립트 파싱 시 `--json` 권장)
  * `--root <경로>`: 테스트나 별도 워크스페이스에서 구동할 때 프로젝트 루트를 지정합니다.
* **UI 셀프 테스트 (헤드리스 점검)**:
  ```powershell
  python tools/designer_tool.py ui --self-test
  ```
* **전체 프로젝트 데이터 교차 무결성 검증**:
  ```powershell
  python tools/designer_tool.py validate [--json]
  ```
  * 모든 `data/*.json`, `data/maps/*.txt`, `data/art_mapping.txt`의 ID 참조·파일 존재·스폰/워프 좌표 통행 가능 여부를 일괄 검증합니다.

---

## 1. 맵 제작 및 수정 (`map`)

### 구현된 기능 목록 (UI 탭 1 + CLI)
| 기능 | UI 동작 | CLI 명령어 |
| :--- | :--- | :--- |
| 맵 목록 조회 | 상단 `맵 선택` 드롭다운 | `map list [--json]` |
| 맵 타일 배열 조회 | 중앙 PNG 타일 캔버스 렌더링 (줌·격자·실시간 고스트 미리보기) | `map show <map_id> [--json]` |
| 새 맵 생성 | `새 맵` 다이얼로그 (`data/maps/<id>.txt` + `maps.json` 자동 등록) | `map create --id <id> --name <이름> [--type town\|field\|boss] [--width 24] [--height 18] [--fill-tile 0] [--border-tile 6]` |
| 맵 삭제 | — | `map delete --id <id> [--keep-txt]` |
| 단일/브러시 타일 수정 | `브러시` 모드 좌클릭/드래그 (두께 `1~9`, 대칭 `없음/좌우/상하/4방`, 우클릭 스포이드, `Ctrl+Z` Undo / `Ctrl+Y` Redo) | `map set-tile --id <id> --x <x> --y <y> --tile <tile_id>` |
| 사각형 영역 채우기 (좌표 범위) | — | `map fill --id <id> --x0 <x0> --y0 <y0> --x1 <x1> --y1 <y1> --tile <tile_id>` |
| 직사각형 정밀·드래그 배치 | `직사각형(드래그)` 또는 우측 `정밀 도형 · 함수 배치 → 직사각형` 탭 (**왼쪽 위 꼭짓점 `(x,y)`** / **중심점 `(cx,cy)`** + 가로/세로 `W×H`, 내부 채움/테두리 두께, 맵 클릭 좌표 지정, 미리보기) | `map rect --id <id> --tile <T> --x <X> --y <Y> --w <W> --h <H> [--anchor top-left\|center] [--outline] [--thickness 1] [--symmetry none\|x\|y\|xy]` |
| 직선 정밀·드래그 배치 | `직선(드래그)` 또는 우측 `직선` 탭 (`(x0,y0)→(x1,y1)`, 브레젠험 무끊김 직선 + 두께 `1~9`, 맵 클릭 시작/끝 지정, 미리보기) | `map line --id <id> --tile <T> --x0 <X0> --y0 <Y0> --x1 <X1> --y1 <Y1> [--thickness 1] [--symmetry none\|x\|y\|xy]` |
| 수학 함수 곡선 배치 | `타원/원(드래그)` 또는 우측 `함수 곡선` 탭 (**일차·이차·사인·코사인·원/타원**, 가로 `y=f(x)`/세로 `x=f(y)`, 범위·두께·위/아래 채움·빠른 프리셋·미리보기) | `map curve --id <id> --tile <T> --func linear\|quadratic\|sine\|cosine\|ellipse [--axis x\|y] [--start S] [--end E] [--a ...] [--b ...] [--h ...] [--k ...] [--amp ...] [--period ...] [--phase ...] [--cx ...] [--cy ...] [--rx ...] [--ry ...] [--filled] [--fill-side none\|above\|below] [--thickness 1] [--symmetry ...]` |
| 특정 타일 일괄 치환 | 우측 `일괄·유틸 → 특정 타일 일괄 치환` (전체 맵 또는 지정 사각 영역 내 치환) | `map replace --id <id> --from-tile <A> --to-tile <B> [--rect x0,y0,x1,y1]` |
| 영역 무작위 흩뿌리기 (Scatter) | 우측 `일괄·유틸 → 무작위 흩뿌리기` (밀도%, 특정 타일 위에만 배치, 시드, 미리보기) | `map scatter --id <id> --tile <T> --x0 <X0> --y0 <Y0> --x1 <X1> --y1 <Y1> [--density 0.2] [--only-on <T2>] [--seed N]` |
| 영역 복사 / 스탬프 찍기 | `스탬프 복사` 드래그 → `스탬프 찍기` 클릭 (+ 좌우/상하 반전·90° 회전) | — |
| 연속 영역 채우기 (Flood Fill) | `채우기(Fill)` 모드 클릭 | `map flood-fill --id <id> --x <x> --y <y> --tile <tile_id>` |
| 맵 크기 조절 | `크기` 버튼 | `map resize --id <id> --width <w> --height <h> [--fill-tile 0]` |
| 맵/워프/스폰 무결성 검증 | `검증` 버튼 | `map validate [--json]` |

### CLI 예시
```powershell
python tools/designer_tool.py map list --json
python tools/designer_tool.py map create --id dark_cave --name "어둠의 동굴" --type field --width 20 --height 16 --fill-tile 3 --border-tile 9 --json
python tools/designer_tool.py map rect --id map_hanyang --tile 2 --x 24 --y 16 --w 12 --h 6 --anchor center --json
python tools/designer_tool.py map rect --id map_hanyang --tile 3 --x 6 --y 4 --w 10 --h 8 --anchor top-left --outline --thickness 1 --json
python tools/designer_tool.py map line --id map_hanyang --tile 2 --x0 2 --y0 16 --x1 45 --y1 16 --thickness 3 --json
python tools/designer_tool.py map curve --id map_hanyang --tile 5 --func sine --start 2 --end 45 --amp 3 --period 20 --k 24 --thickness 2 --json
python tools/designer_tool.py map scatter --id map_hanyang --tile 4 --x0 1 --y0 1 --x1 46 --y1 30 --density 0.15 --only-on 0 --seed 42 --json
python tools/designer_tool.py map replace --id dark_cave --from-tile 3 --to-tile 2 --json
python tools/designer_tool.py map validate --json
```

---

## 2. 아트 리소스 업로드 및 매핑 관리 (`art`)

### 카테고리 및 자동 Art ID 대역
`tiles`(1~99), `characters`(101~199), `monsters`(201~299), `boss`(301~399), `npcs`(401~499), `items`(501~599), `effects`(601~699), `props`(701~799, 대형 맵 오브젝트·돌탑·석등·봉화대 등)

### 구현된 기능 목록 (UI 탭 2 + CLI)
| 기능 | UI 동작 | CLI 명령어 |
| :--- | :--- | :--- |
| 매핑된 아트 목록 & 규격 조회 | 좌측 갤러리 목록 + PNG 미리보기 + 카테고리 필터 | `art list [--category all\|tiles\|characters\|monsters\|boss\|npcs\|items\|effects] [--json]` |
| 이미지 업로드 & 자동 등록 | 파일 선택 → PNG 변환/리사이즈 → `assets/<카테고리>/` 저장 → `data/art_mapping.txt` & `docs/art/art_resources.md` 자동 갱신 (+ 대기중 요구사항 완료 연결 가능) | `art upload --file <경로> --category <카테고리> [--id <art_id>] [--name <파일명>] [--resize WxH] [--concept <설명>] [--fulfill-request REQ-001] [--overwrite] [--json]` |
| 아트 매핑 제거 | — | `art remove --id <art_id> [--delete-file] [--json]` |
| 아트 파일 누락 검증 | `무결성 검증` 버튼 | `art verify [--json]` |

### CLI 예시
```powershell
python tools/designer_tool.py art list --category items --json
python tools/designer_tool.py art upload --file C:\tmp\ice_sword.png --category items --name item_sword_ice --resize 32x32 --concept "얼음 결정이 박힌 장검 아이콘" --fulfill-request REQ-001 --json
python tools/designer_tool.py art verify --json
```

---

## 3. 아트 리소스 요구사항 기록 — LLM 이미지 생성 준비 큐 (`art-req`)

저장 파일: `data/art_requests.json`  
상태 값: `pending`(**아직 없지만 요구된 상태**), `fulfilled`(생성/업로드 완료), `cancelled`(취소)

### 구현된 기능 목록 (UI 탭 3 + CLI)
| 기능 | UI 동작 | CLI 명령어 |
| :--- | :--- | :--- |
| 요구사항 목록 조회 (기본: `pending`) | 상태 라디오 필터 + 검색창 + `LLM용 Pending JSON 미리보기` | `art-req list [--status pending\|fulfilled\|cancelled\|all] [--json]` |
| 신규 요구사항 등록 (`pending`) | 제목·카테고리·규격·권장 Art ID·짧은 설명 입력 후 `신규 등록` | `art-req add --title <제목> --prompt <짧은 설명> [--category items] [--size 32x32] [--art-id <id>] [--target-path <경로>] [--notes <메모>] [--json]` |
| 요구사항 수정 / 상태 변경 | 선택 항목 편집 후 `선택 항목 수정 저장` | `art-req update --id REQ-001 [--title ...] [--prompt ...] [--category ...] [--size ...] [--status pending\|fulfilled\|cancelled] [--notes ...] [--json]` |
| 완료 처리 (Art ID 연결) | 업로드 탭의 `요구사항 완료 연결` 또는 상태 변경 | `art-req fulfill --id REQ-001 --art-id <art_id> [--path <최종경로>] [--json]` |
| 요구사항 삭제 | `삭제` 버튼 | `art-req delete --id REQ-001 [--json]` |
| 지원 AI 생성 모델/키 상태 조회 | 하단 `AI 이미지 생성 모델 연동` 패널 드롭다운 | `art-req providers [--json]` |
| **Pending 요구사항 → AI 시안 자동 생성** | `선택 항목 시안 생성` / `전체 Pending 일괄 생성` (비동기 진행바·중지·로컬 키 설정 저장 `art_staging/.art_gen_config.json`·완료 후 탭 9 바로가기) | `art-req generate [--id REQ-033 \| --all-pending] [--provider gemini_image\|gemini_imagen\|openai\|sd_webui\|dry_run] [--model <ID>] [--api-key <KEY>] [--endpoint <URL>] [--variants 3] [--no-remove-bg] [--style "<지시>"] [--json]` |

### AI 이미지 생성 연동 & 2단계 검토 워크플로우
1. 지원 프로바이더 5종: `gemini_image`(`gemini-2.5-flash-image`, `GEMINI_API_KEY`), `gemini_imagen`(`imagen-3.0-generate-002`), `openai`(`gpt-image-1`/`dall-e-3`, `OPENAI_API_KEY`), `sd_webui`(로컬 `http://127.0.0.1:7860/sdapi/v1/txt2img`), `dry_run`(API 키 없이 오프라인 파이프라인 검증).
2. 생성 시 카테고리별 조선 HD-2D 픽셀아트 프롬프트 확장 + 3종 스타일 변주(`v1_A`/`v1_B`/`v1_C`) + 외곽 홍수채움 RGBA 투명 배경 제거·타깃 규격 리사이즈를 자동 수행해 **`art_staging/<session>/` 및 `preview_sheet.png`에 안전하게 등록**합니다. (정식 `assets/`를 즉시 덮어쓰지 않음)
3. 생성 후 **탭 9 (`9. 아트 시안 검토`)** 또는 `art-stage approve`로 마음에 드는 안을 선택해 정식 `assets/`·`data/art_mapping.txt`·`docs/art/art_resources.md`에 반영합니다.
```powershell
python tools/designer_tool.py art-req providers
python tools/designer_tool.py art-req generate --id REQ-033 --provider gemini_image --variants 3 --json
python tools/designer_tool.py art-req generate --all-pending --provider dry_run --variants 3 --json
```

---

## 4. 기획 문서 편집기 — JSON 파싱 · 검색 · 수정 (`doc`)

지원 문서 키(`--doc`): `items`, `monsters`, `bosses`, `npcs`, `quests`, `maps`, `tiles`, `player`, `strings`, `skills`, `keybindings`

### 구현된 기능 목록 (UI 탭 4 + CLI)
| 기능 | UI 동작 | CLI 명령어 |
| :--- | :--- | :--- |
| 기획 JSON 목록 & 항목 수 조회 | 상단 `기획 문서(JSON)` 콤보박스 | `doc list [--json]` |
| 키워드 검색 (단일 / 전체 문서 통합) | 상단 검색창 + `전체 JSON 통합 검색` 체크박스 | `doc search --query <검색어> [--doc <문서키>] [--json]` |
| 항목 조회 | 좌측 목록 클릭 시 우측 동적 폼에 파싱 출력 | `doc get --doc <문서키> [--id <레코드ID>] [--json]` |
| 항목 필드 편집 및 저장 | 우측 폼(문자/숫자/불리언/중첩 JSON) 수정 후 `변경사항 저장` | `doc set --doc <문서키> --id <레코드ID> (--field <필드> --value <값> \| --patch-json '<JSON>') [--json]` |
| 신규 항목 추가 / 복제 | `+ 신규 추가` / `복제` 버튼 | `doc add --doc <문서키> --json-data '<JSON>' [--json]` |
| 항목 삭제 | `삭제` 버튼 | `doc delete --doc <문서키> --id <레코드ID> [--json]` |
| 전체 기획 JSON 교차 참조 검증 | `전체 데이터 무결성 검증` 버튼 | `doc validate [--json]` |

### CLI 예시
```powershell
python tools/designer_tool.py doc list --json
python tools/designer_tool.py doc search --query "슬라임" --json
python tools/designer_tool.py doc get --doc items --id sword_steel --json
python tools/designer_tool.py doc set --doc items --id sword_steel --field price --value 195 --json
python tools/designer_tool.py doc set --doc monsters --id slime --patch-json '{"max_hp": 55, "gold_reward": 22}' --json
python tools/designer_tool.py doc validate --json
```

---

## 5. 로비 화면 편집 (`lobby`)

저장 파일: `data/ui_layout.json` (`lobby` 섹션, 기준 해상도 `1280×720`)  
C++ 게임의 `UIManager::RenderTitleScreen()`이 이 데이터를 직접 읽어 배경 그라데이션과 모든 요소(`sprite`, `text`, `guide_card`, `button`, `panel`)를 동적으로 렌더링합니다.

### 구현된 기능 목록 (UI 탭 5 + CLI)
| 기능 | UI 동작 | CLI 명령어 |
| :--- | :--- | :--- |
| 로비 레이아웃 조회 | 1280×720 축소 WYSIWYG 캔버스 + 하단 요소 목록 | `lobby show [--json]` |
| 배경 그라데이션 색상 편집 | 상단/하단 RGBA 입력 및 색상 선택기 | `lobby set-bg [--top R,G,B,A] [--bottom R,G,B,A] [--json]` |
| 요소 위치/크기/스타일/텍스트/아트 편집 | 캔버스 드래그 이동·우하단 핸들 리사이즈(8px 스냅) + 우측 인스펙터 | `lobby set --id <id> [--x N] [--y N] [--width N] [--height N] [--visible true\|false] [--art-id N] [--font-size N] [--text-key K] [--text T] [--align left\|center\|right] [--color RGBA] [--bg-color RGBA] [--hover-color RGBA] [--border-color RGBA] [--patch-json '<JSON>'] [--json]` |
| 커스텀 요소 추가 | `+ 텍스트 추가` / `+ 스프라이트 추가` / `+ 패널 추가` | `lobby add --json-data '<JSON>' [--json]` |
| 요소 삭제 | `선택 요소 삭제` | `lobby delete --id <id> [--json]` |
| 기본 레이아웃 복원 | `기본값 복원` | `lobby reset [--json]` |

### CLI 예시
```powershell
python tools/designer_tool.py lobby show --json
python tools/designer_tool.py lobby set-bg --top 14,20,38,255 --bottom 48,18,28,255 --json
python tools/designer_tool.py lobby set --id start_button --y 600 --width 300 --bg-color 40,115,65,255 --json
python tools/designer_tool.py lobby add --json-data '{"id":"version_tag","type":"text","x":1080,"y":688,"width":180,"height":24,"text":"v1.1","font_size":14,"align":"right"}' --json
```

---

## 6. 인플레이 UI (HUD & 팝업창) 편집 (`ui-hud`)

저장 파일: `data/ui_layout.json` (`hud.widgets` 섹션, 기준 해상도 `1280×720`)  
편집 가능 위젯 ID (`17종`):
* **상시 HUD (`group: hud`)**: `player_status`, `map_banner`, `boss_bar`, `quest_tracker`, `minimap`, `action_bar`, `item_quick_bar`, `toast_area`
* **팝업창 (`group: popup`)**: `dialogue_panel`, `shop_panel`, `inventory_panel`, `quest_log_panel`, `skill_panel`, `stats_panel`, `world_map_panel`, `settings_panel`, `exit_panel`

### 구현된 기능 목록 (UI 탭 6 + CLI)
| 기능 | UI 동작 | CLI 명령어 |
| :--- | :--- | :--- |
| 인플레이 UI 위젯 목록 조회 | 1280×720 축소 WYSIWYG 캔버스 (`팝업창 함께 표시` 토글) + 위젯 목록 | `ui-hud list [--json]` |
| 단일 위젯 상세 조회 | 위젯 클릭 시 우측 인스펙터 표시 | `ui-hud get --id <widget_id> [--json]` |
| 위젯 위치/크기/표시여부/색상/미니맵 셀 편집 | 캔버스 드래그 이동·우하단 핸들 리사이즈(8px 스냅) + 우측 인스펙터 | `ui-hud set --id <widget_id> [--x N] [--y N] [--width N] [--height N] [--visible true\|false] [--cell-size N] [--bg-color RGBA] [--border-color RGBA] [--accent-color RGBA] [--patch-json '<JSON>'] [--json]` |
| 기본 레이아웃 복원 | `기본값 복원` | `ui-hud reset [--json]` |
| UI 레이아웃 무결성 검증 | `전체 데이터 무결성 검증`에 포함 | `ui-hud validate [--json]` |

### CLI 예시
```powershell
python tools/designer_tool.py ui-hud list --json
python tools/designer_tool.py ui-hud set --id minimap --x 14 --y 570 --cell-size 6 --json
python tools/designer_tool.py ui-hud set --id quest_tracker --visible false --json
python tools/designer_tool.py ui-hud validate --json
```

---

## 7. 스킬 파이프라인 편집기 (`skill`)

저장 파일: `data/skills.json`  
C++ `SkillManager`의 **Data-Driven Composite + Atomic Effect Registry**에 등록된 11종 공용 원자 효과(`damage_aoe`, `damage_target`, `stun`, `heal`, `shield`, `buff_stat`, `dash_impulse`, `spawn_projectile`, `spawn_zone`, `vfx`, `restore_resource`)를 시각적 플로우/트리 UI 및 CLI로 조합해 신규 스킬을 제작합니다.

### 중첩 파이프라인 노드 경로 (`--path` / `--parent`) 규격
* 루트 효과: `"0"`, `"1"`, `"2"` ...
* 투사체 적중 하위(`on_hit`): `"0.on_hit.0"`, `"0.on_hit.1"`
* 장판 폭발 하위(`on_explode`): `"0.on_hit.0.on_explode.0"` (다단계 연쇄 지원)

### 구현된 기능 목록 (UI 탭 7 + CLI)
| 기능 | UI 동작 | CLI 명령어 |
| :--- | :--- | :--- |
| 등록된 공용 원자 효과 목록 조회 | `공용 효과` 팔레트 콤보박스 | `skill effects [--json]` |
| 전역 스킬 슬롯·경공 설정 조회/수정 | 상단 `기본 슬롯 / 최대 슬롯 / 확장 비용` + `슬롯 설정 저장` | `skill config [--default-slots N] [--max-slots N] [--expand-cost N] [--default-equipped id1,id2] [--default-gyeonggong <id>] [--json]` |
| 스킬 목록 & 파이프라인 요약 조회 | 좌측 스킬 목록 | `skill list [--json]` |
| 스킬 상세 & 파이프라인 트리 조회 | 중앙 시각적 플로우 캔버스 + 계층 트리 + 우측 JSON 미리보기 | `skill show --id <skill_id> [--json]` |
| 신규 스킬(초식·심법·경공) 생성 / 복제 / 삭제 | `+ 새 스킬` / `스킬 복제` / `스킬 삭제` | `skill create --id <id> --name <이름> [--school martial\|dosul] [--kind active\|passive\|gyeonggong] [--passive-trigger none\|always\|on_hit\|on_crit\|on_kill\|on_damaged\|on_low_hp] [--passive-threshold 0.4] [--passive-bonus-json '<JSON>'] [--desc ...] [--icon 602] [--cost-type mp\|energy\|hp\|cast\|none] [--cost 20] [--costs-json '[{"type":"mp","amount":20},{"type":"cast","amount":1.5}]'] [--cast-time 1.5] [--cast-anim meditate\|dosul] [--cast-fx-style qi_gather\|dosul_circle\|charge_aura] [--cooldown 4.0] [--unlock-level 1] [--cast-glyph 火] [--cast-halo-color R,G,B,A] [--cast-glyph-color R,G,B,A] [--cast-halo-duration F] [--effects-json '<JSON>']` / `skill duplicate --id <src> --new-id <dst>` / `skill delete --id <id>` |
| 스킬 기본 메타 & 복합 다중 코스트 편집 | 좌측 `스킬 기본 정보` + `복합 코스트 (다중 동시 적용)` 폼 + `기본 정보 저장` | `skill set-meta --id <id> [--name ...] [--school martial\|dosul] [--kind active\|passive\|gyeonggong] [--passive-trigger ...] [--passive-threshold F] [--passive-bonus-json '<JSON>'] [--desc ...] [--icon N] [--cost-type ...] [--cost N] [--costs-json '[{"type":"mp","amount":20},{"type":"hp","amount":10},{"type":"cast","amount":1.2}]'] [--cast-time F] [--cast-anim ...] [--cast-fx-style ...] [--cooldown F] [--unlock-level N] [--cast-glyph 글자] [--cast-halo-color R,G,B,A] [--cast-glyph-color R,G,B,A] [--cast-halo-duration F]` |
| 파이프라인 효과 노드 추가 (루트/하위) | `+ 루트 추가` / `+ 하위(on_hit/explode)` | `skill add-effect --id <id> --type <effect_type> [--parent <path>] [--branch on_hit\|on_explode] [--index N] [--params-json '<JSON>']` |
| 효과 노드 파라미터/타입 편집 | 캔버스/트리 노드 클릭 → 우측 동적 인스펙터 → `효과 노드 속성 저장` | `skill set-effect --id <id> --path <path> (--field <k> --value <v> \| --params-json '<JSON>')` |
| 효과 노드 순서 이동 / 삭제 | `▲` / `▼` / `삭제` 버튼 | `skill move-effect --id <id> --path <path> --dir up\|down` / `skill remove-effect --id <id> --path <path>` |
| 스킬 데이터 무결성 검증 | `스킬 검증` 버튼 | `skill validate [--json]` |

### CLI 예시 (투사체 → 적중 시 장판 → 폭발 시 광역 피해 + 스턴 조합)
```powershell
python tools/designer_tool.py skill effects --json
python tools/designer_tool.py skill create --id frost_nova_orb --name "빙결 파열탄" --cost-type mp --cost 30 --cooldown 5.0 --json
python tools/designer_tool.py skill add-effect --id frost_nova_orb --type spawn_projectile --params-json '{"count":2,"spread_deg":20,"speed":260,"atk_multiplier":1.0}' --json
python tools/designer_tool.py skill add-effect --id frost_nova_orb --parent 0 --type spawn_zone --params-json '{"target":"hit_point","radius":52,"telegraph_sec":0.5}' --json
python tools/designer_tool.py skill add-effect --id frost_nova_orb --parent 0.on_hit.0 --type damage_aoe --params-json '{"radius":52,"atk_multiplier":1.4}' --json
python tools/designer_tool.py skill add-effect --id frost_nova_orb --parent 0.on_hit.0 --type stun --params-json '{"radius":52,"duration":1.5}' --json
python tools/designer_tool.py skill show --id frost_nova_orb
python tools/designer_tool.py skill validate --json
```

---

## 8. 역할별 설계 문서 편집기 (`docs`)

프로젝트 설계 문서는 3개 역할 디렉토리로 분리되며, `docs` 서브커맨드는 `--role` 인자에 따라 **해당 역할 디렉토리 내부의 `.md` 파일만** 편집하도록 권한을 강제합니다. (상위 경로 `..`나 타 역할 디렉토리 접근 시 즉시 차단)

| 역할 (`--role`) | 대응 모드 | 허용 디렉토리 | 주요 문서 |
| :--- | :--- | :--- | :--- |
| `designer` | `[기획자 모드]` | `docs/designer/` | `game_design.md`, `tile_design.md` |
| `art` | `[아트 모드]` | `docs/art/` | `art_resources.md` |
| `code` (별칭 `coder`) | `[에이전트 모드]` | `docs/code/` | `architecture.md`, `designer_tool_cli.md` |

### 구현된 기능 목록 (CLI)
| 기능 | CLI 명령어 |
| :--- | :--- |
| 역할별 문서 목록 조회 | `docs list [--role all\|designer\|art\|code\|coder] [--json]` |
| 문서 읽기 (전체 / 줄 범위) | `docs read --role <role> --file <name.md> [--start-line N] [--end-line M] [--json]` |
| 문서 전체 덮어쓰기 / 신규 생성 | `docs write --role <role> --file <name.md> (--content "<텍스트>" \| --content-file <파일>) [--create] [--json]` |
| 문서 내 특정 문자열 치환 | `docs replace --role <role> --file <name.md> (--target "<원본>" \| --target-file <파일>) (--replacement "<교체>" \| --replacement-file <파일>) [--all] [--json]` |
| 특정 마크다운 헤딩 섹션 교체/추가 | `docs set-section --role <role> --file <name.md> --heading "<## 제목>" (--content "<본문>" \| --content-file <파일>) [--json]` |
| 문서 끝 내용 추가 | `docs append --role <role> --file <name.md> (--content "<내용>" \| --content-file <파일>) [--json]` |
| 문서 삭제 | `docs delete --role <role> --file <name.md> [--json]` |

### CLI 예시
```powershell
# 전체 역할별 문서 목록 확인
python tools/designer_tool.py docs list --json

# [기획자 모드] docs/designer/tile_design.md 섹션 갱신
python tools/designer_tool.py docs set-section --role designer --file tile_design.md --heading "## 3.2 맵별 배치 설계" --content-file C:\tmp\section.md --json

# [아트 모드] docs/art/art_resources.md 전체 재작성
python tools/designer_tool.py docs write --role art --file art_resources.md --content-file C:\tmp\art_resources_joseon.md --json
```

---

## 9. 아트 시안 스테이징 및 검토 워크플로우 (`art-stage`)

저장 디렉토리: `art_staging/<session_id>/` (로컬 전용, `.gitignore`에 의해 `art_staging/README.md`만 Git 추적)  
`CMakeLists.txt`의 `SyncRuntimeAssets` 미러링 대상(`assets/`)과 완전히 분리되어 미확정 시안이 빌드에 섞이지 않으며, 후보 등록 시마다 **체커보드 배경 + 라벨 + 1x/2x 확대가 합성된 `preview_sheet.png`**를 자동 생성합니다.

### 구현된 기능 목록 (UI 탭 9 `아트 시안 검토` + CLI)
| 기능 | UI 동작 (탭 9 `아트 시안 검토`) | CLI 명령어 |
| :--- | :--- | :--- |
| 검토 세션 생성 | — | `art-stage create --id <session_id> --category <카테고리> [--art-id N] [--name <파일명>] [--size WxH] [--concept <설명>] [--fulfill-request REQ-XXX] [--prompt <프롬프트>] [--notes <메모>] [--json]` |
| 시안 후보 추가 & `preview_sheet.png` 자동 갱신 | — | `art-stage add --session <session_id> --file <PNG경로> [--label v1_A] [--prompt <변주설명>] [--notes <메모>] [--resize WxH] [--json]` |
| 사용자 피드백 기록 | 하단 `메모 / 수정 피드백` 입력란 | `art-stage feedback --session <session_id> --text "<피드백>" [--json]` |
| 비교 시트(`preview_sheet.png`) 수동 재생성 | 상단 `프리뷰 재생성` 버튼 + 확대(`맞춤/100%/150%/200%`) | `art-stage preview --session <session_id> [--json]` |
| 검토 세션 목록 조회 | 좌측 상태(`검토+보류`/`검토중`/`보류`/`승인됨`/`전체`)·분류·검색 필터 | `art-stage list [--status all\|active\|review\|hold\|approved\|discarded] [--json]` |
| 단일 세션 상세·후보·피드백 조회 | 좌측 세션 클릭 시 `preview_sheet.png` & 후보 체크박스 로드 | `art-stage show --session <session_id> [--json]` |
| **후보 단일·복수 채택 / 전부 보류 결정 저장** | 후보 체크박스(1개·복수·`전부 선택`) + `선택안 저장 & 다음 ▶` / `전부 보류 (Hold) & 다음 ▶` / `결정 초기화` | `art-stage decide --session <session_id> (--select v1_A[,v1_B,...] \| --hold \| --reset) [--note "<피드백>"] [--json]` |
| **전체 검토 결정 요약 조회** | 상단 `검토 결과 복사 (채팅용)` 버튼 | `art-stage decisions [--status active\|all\|review\|hold\|approved] [--json]` |
| **채택 완료 세션 일괄 승격** | 상단 `선택 완료 전체 일괄 승격` 버튼 (보류/미정 자동 유지) | `art-stage apply-decisions [--sessions s1,s2] [--overwrite] [--json]` |
| 선택 후보 정식 승격 (단일 또는 콤마 구분 복수 승격) | 하단 `현재 세션 즉시 승격` 버튼 (복수 선택 시 추가 후보는 자동 ID 배정) | `art-stage approve --session <session_id> --candidate <라벨[,라벨2,...]> [--overwrite] [--art-id N] [--name <파일명>] [--concept <설명>] [--fulfill-request REQ-XXX] [--resize WxH] [--cleanup] [--json]` |
| 세션 폐기 / 삭제 | — | `art-stage discard --session <session_id> [--keep-files] [--json]` |
| 완료·폐기 세션 일괄 정리 | — | `art-stage clean [--status approved\|discarded\|all] [--json]` |

### CLI 예시 (`[아트 모드]` 3안 비교 → 피드백 → 확정 승격)
```powershell
# 1. 검토 세션 생성
python tools/designer_tool.py art-stage create --id tiger_hd2d --category monsters --art-id 207 --name mountain_tiger --size 160x40 --concept "백두 산군 호랑이 HD-2D" --json

# 2. 1차 3안(A/B/C) 등록 -> art_staging/tiger_hd2d/preview_sheet.png 자동 생성
python tools/designer_tool.py art-stage add --session tiger_hd2d --label v1_A --file C:\tmp\tiger_a.png --prompt "전통 민화풍 강렬한 황금 줄무늬" --json
python tools/designer_tool.py art-stage add --session tiger_hd2d --label v1_B --file C:\tmp\tiger_b.png --prompt "어두운 숲 위엄형 백두 호랑이" --json
python tools/designer_tool.py art-stage add --session tiger_hd2d --label v1_C --file C:\tmp\tiger_c.png --prompt "백호 영물 변주" --json

# 3. 피드백 기록 후 2차 시안 추가 (선택)
python tools/designer_tool.py art-stage feedback --session tiger_hd2d --text "B안 실루엣에 A안 황금빛 줄무늬 조합" --json
python tools/designer_tool.py art-stage add --session tiger_hd2d --label v2_A --file C:\tmp\tiger_v2a.png --prompt "B실루엣+A색감" --json

# 4. 최종 승인 후보 정식 assets/ 반영 (세션 폴더는 approved 상태로 유지)
python tools/designer_tool.py art-stage approve --session tiger_hd2d --candidate v2_A --overwrite --json
```

---

## 10. 무기 손 소켓 편집기 (`socket` · GUI 탭 8)

저장 파일: `data/weapon_sockets.json`  
캐릭터 애니메이션 시트별(`101 대기`, `102 걷기`, `103 공격-순수동작`, `105 공격-검기포함`, `106 공격-발도검기` 등)로 **8방향 × 4프레임의 무기 자루 픽셀 좌표(`x`, `y`), 회전 각도(`angle`), Z-Order(`behind`)**를 사람이 시각적으로 직접 지정합니다.  
엔진(`EntityManager::RenderPlayer`)은 원본 시트 픽셀 좌표를 월드 표시 크기(`render_width/height`)로 자동 환산해 무기를 부착합니다.

### 구현된 기능 목록 (UI 탭 8 + CLI)
| 기능 | UI 동작 (탭 8 `무기 손 소켓`) | CLI 명령어 |
| :--- | :--- | :--- |
| 등록된 소켓 시트 목록 조회 | 상단 `애니메이션 시트` 콤보박스 | `socket list [--json]` |
| 시트/방향/프레임 소켓 조회 | 방향(0~7)·프레임(F0~F3) 라디오 선택 + 4배 확대 체커보드 캔버스 & 실시간 무기 회전 미리보기 | `socket get --art-id <103> [--dir 0..7] [--frame 0..3] [--json]` |
| 손 위치·각도·Z-Order 편집 | 캔버스 **좌클릭/드래그(손 위치)** · **우클릭 드래그/휠(무기 각도)** · `몸 뒤로 그리기` 토글 + `▶ 애니메이션 재생` | `socket set --art-id <103> --dir <0..7> --frame <0..3> --x <X> --y <Y> [--angle <DEG>] [--behind true\|false] [--json]` |
| 좌우 대칭 방향 자동 미러링 | `대칭 미러링 (동→서 / 서→동)` 버튼 (`SE↔SW`, `E↔W`, `NE↔NW` 자동 반전) | `socket mirror --art-id <103> [--from-left] [--json]` |
| 시트 간 소켓 전체 복사 | `다른 시트로 복사` 버튼 (예: `103` → `105` 1클릭 복제) | `socket copy --src <103> --dst <105> [--json]` |
| 신규 애니메이션 시트 등록 | `+ 시트 등록` 버튼 (향후 `107 도술` 등 확장) | `socket add-sheet --art-id <ID> [--name "<이름>"] [--frame-width 96] [--frame-height 96] [--json]` |
| 소켓 무결성 검증 | `전체 데이터 무결성 검증`에 자동 포함 | `socket validate [--json]` |

### CLI 예시
```powershell
python tools/designer_tool.py socket list --json
python tools/designer_tool.py socket set --art-id 103 --dir 6 --frame 1 --x 78.0 --y 52.0 --angle 0.0 --behind false --json
python tools/designer_tool.py socket mirror --art-id 103 --json
python tools/designer_tool.py socket copy --src 103 --dst 105 --json
python tools/designer_tool.py socket validate --json
```

---

## 11. 스토리 / 시나리오 초안 & 피드백 워크플로우 (`story`)

저장 경로: `docs/designer/story/<story_id>.json` (구조화 원본) + `docs/designer/story/<story_id>.md` (자동 렌더링 검토 대본)  
시나리오 기획 초안을 바로 확정하지 않고 **버전 관리(`v1`, `v2`, ...) · 챕터별 피드백 이력(`FB-01`) · 개정 · 최종 승인(`draft` → `review` → `approved`)** 흐름으로 협업합니다.

### 구현된 CLI 명령어
| 기능 | CLI 명령어 |
| :--- | :--- |
| 시나리오 목록·상태 조회 | `story list [--status all\|draft\|review\|approved] [--json]` |
| 시나리오 상세 조회 | `story show --id <story_id> [--json]` |
| 초안 생성 + 마크다운 대본 자동 렌더링 | `story create --id <story_id> (--json-file <파일> \| --json-data '<JSON>') [--status review] [--overwrite] [--json]` |
| 피드백 등록 (전체/챕터 단위) | `story feedback --id <story_id> --target <general\|title\|ch1\|...> --text "<피드백>" [--json]` |
| 피드백 반영 완료 처리 | `story resolve --id <story_id> --fb-id <FB-01> [--note "<반영 메모>"] [--json]` |
| 시나리오 개정 (버전업 `v+1` + 마크다운 갱신) | `story revise --id <story_id> (--json-file <파일> \| --json-data '<JSON>') --note "<개정 요약>" [--resolve-feedback] [--json]` |
| 최종 승인 (`status: approved`) | `story approve --id <story_id> [--note "<승인 메모>"] [--json]` |
| 마크다운 검토 시트 재생성 | `story render --id <story_id> [--json]` |

### CLI 예시
```powershell
python tools/designer_tool.py story list --json
python tools/designer_tool.py story feedback --id main_act1 --target ch3 --text "도력 각성 연출에 스승의 붓글씨 대사 강화" --json
python tools/designer_tool.py story approve --id main_act1 --note "메인 스토리 1막 최종 확정" --json
```

---

## 12. 보스 원자 액션 행동트리 & 강화학습 MDP 편집기 (`boss-bt`)

저장 파일: `data/bosses.json` (`behavior_tree` 섹션)  
보스의 모든 행동을 **8종 이산 원자 액션(`BossActionId 0..7` = 강화학습 MDP Action Space)**으로 분리해, 기획자가 JSON/CLI로 행동트리(`selector`/`sequence`/`condition`/`action`)를 조합하거나 추후 RL 정책(`SetBossRLPolicy`)을 그대로 연결할 수 있습니다.

### 구현된 CLI 명령어
| 기능 | CLI 명령어 |
| :--- | :--- |
| 이산 원자 액션(MDP Action Space 0~7) 목록 조회 | `boss-bt actions [--json]` |
| 보스별 행동트리 상태 목록 | `boss-bt list [--json]` |
| 특정 보스 행동트리 조회 | `boss-bt show --id <boss_id> [--json]` |
| 보스 행동트리 루트 교체 | `boss-bt set --id <boss_id> (--json-file <파일> \| --json-data '<JSON>') [--json]` |
| 보스 행동트리 노드 추가 | `boss-bt add-node --id <boss_id> [--parent root\|0.1] --json-data '<JSON>' [--json]` |
| 보스 행동트리 & 액션 ID 무결성 검증 | `boss-bt validate [--json]` |

---

## 13. 몬스터 성향(아키타입) & 지역 기대 레벨 밸런스 (`balance` · GUI 탭 10)

저장 파일: `data/maps.json` (`expected_level`), `data/monsters.json` (`level`, `archetype`, `stat_str/agi/int/luk`, `crit_chance`, `evasion`, `max_hp`, `atk`, `def`, `move_speed`, `attack_cooldown`, `exp_reward`, `gold_reward`)  
각 지역 맵의 평균 기대 레벨(`expected_level`)을 기준으로, 해당 지역에 출몰하는 필드 몬스터들의 스펙을 **5대 아키타입** 특색에 맞게 일괄 스케일링합니다.

### 5대 몬스터 아키타입 (`balance archetypes`)
* **`bruiser` (전사형 — 힘 특화)**: 높은 근력(STR)·공격력, 높은 체력, 적당한 속도·치명타.
* **`agile` (민첩형 — 민첩 특화)**: 높은 신법(AGI)·이동속도·빠른 공격주기·높은 회피율(`evasion`)과 치명타(`crit_chance`), 낮은 체력·방어.
* **`mystic` (술사형 — 영력 특화)**: 높은 영력(INT)·치명타·중상 공격력, 낮은 물리 방어.
* **`tank` (방벽형 — 체력/방어 특화)**: 최상급 체력·방어력, 느린 이동속도·긴 공격주기.
* **`balanced` (균형형)**: 전 스탯 균형 배분.

### 구현된 기능 목록 (UI 탭 10 `10. 몬스터·지역 밸런스` 3-서브탭 + CLI)
| 기능 | UI 동작 (탭 10) | CLI 명령어 |
| :--- | :--- | :--- |
| 5대 아키타입 배율표 조회 | 서브탭 1 몬스터 아키타입 드롭다운 | `balance archetypes [--json]` |
| 전 지역 기대 레벨 & 몬스터 EXP/골드/드랍 현황 조회 | 서브탭 1 좌측 지역 목록 + 우측 몬스터 테이블 | `balance summary [--json]` |
| 특정 지역 기대 레벨 변경 + 소속 몬스터 자동 스케일링 | 서브탭 1 지역 `기대 Lv` + `적용` | `balance region --map <map_id> --level <Lv> [--no-scale] [--json]` |
| 개별 몬스터 레벨·아키타입·**사냥 EXP·골드** 직접 제어 | 서브탭 1 우측 `Lv`/`특색`/`EXP`/`골드`/`스펙 재계산` + `몬스터 적용` | `balance monster --id <monster_id> [--level N] [--archetype ...] [--exp N] [--gold N] [--no-recompute] [--json]` |
| **몬스터 사냥 드랍 아이템 테이블 (`drop_table`) 제어** | 서브탭 1 하단 `드랍 아이템 설정` (`+ 추가/수정` · `- 선택 삭제`) | `balance drop-add --id <mon> --item <item_id> --chance 0.3 --min 1 --max 1 [--json]` / `balance drop-remove --id <mon> --item <item_id>` / `balance drop-set --id <mon> --json-data '[...]'` |
| **퀘스트 보상(EXP/골드/아이템) 개별·일괄 제어** | 서브탭 2 `퀘스트 보상 일괄 관리` (맵/메인·서브 필터 + 일괄 배율 + 개별 저장) | `balance quests [--map all\|<id>] [--kind all\|main\|sub] [--json]` / `balance quest-set --id <qid> [--exp N] [--gold N] [--item <id>]` / `balance quest-scale [--exp-mult F] [--gold-mult F] [--map ...] [--kind ...]` |
| **누적 경험치 기댓값 & 예상 레벨 시뮬레이터** | 서브탭 3 `누적 경험치 기댓값 시뮬레이터` (맵별 $n_i$ 사냥 수 + 메인/서브/몬스터 EXP 누적 → 예상 레벨 & 기대 레벨 편차 비교) | `balance exp-curve [--default-kills 8] [--kills-json '{"map_hanyang":6,...}'] [--no-boss] [--json]` |
| 전 지역 기대 레벨 기준 전체 몬스터 일괄 동기화 | 상단 `전체 지역 일괄 자동 밸런싱` 버튼 | `balance auto-sync [--json]` |

### CLI 예시
```powershell
python tools/designer_tool.py balance monster --id hanyang_guard --exp 55 --gold 30 --no-recompute --json
python tools/designer_tool.py balance drop-add --id hanyang_guard --item rice_cake --chance 0.30 --min 1 --max 1 --json
python tools/designer_tool.py balance quests --map map_hanyang --json
python tools/designer_tool.py balance quest-scale --map town --kind sub --exp-mult 1.15 --json
python tools/designer_tool.py balance exp-curve --default-kills 8 --kills-json '{"map_hanyang":5,"map_pocheon":10}' --json
```

---

## 14. 오디오·BGM 리소스 & 상태별 동적 분기 관리 (`audio` · GUI 탭 11)

저장 파일: `data/audio.json`, 음원 디렉토리: `assets/music/{bgm,sfx,ambient}/` (로컬 원본 WAV 마스터는 `.gitignore` 처리된 `musicsrc/` 보관)  
Windows `raylib` 경로 호환성을 위해 **실제 저장 파일명은 엄격한 ASCII 영문(`a-z0-9_.-`)으로 유지**하면서, **한글 곡명(`korean_name`)·BGM 타겟 유형(`target_type`)·타겟 ID 목록(`target_ids`)·참고용 설명(`description`)**과 **우선순위 기반 상태별 동적 BGM 분기 규칙(`routing[]` — 추포령 `hanyang_curfew_alert`, 포졸 추격 `guard_chasing`, 포두 대장 전파 `captain_alerted`, 맵 기본 `map_default`, 전환 시간 `transition_sec: 0.0` 무지연 즉시 전환)**을 통합 관리합니다. 인게임 `AudioManager`가 시작 시 모든 BGM 스트림을 프리로드해 상태 변화 즉시 딜레이 없이 전환하며, `F11` 키로 변경된 `data/audio.json`을 실시간 핫리로드할 수 있습니다.

### 구현된 기능 목록 (UI 탭 11 `11. 오디오·BGM 리소스` — 3개 서브탭 + CLI)
| 기능 | UI 동작 (탭 11 — 1 `음원 라이브러리` / 2 `상태별 BGM 분기 규칙` / 3 `GameAudioForge 계약·요청서 & 수신함`) | CLI 명령어 |
| :--- | :--- | :--- |
| 오디오 리소스 목록 조회 | 서브탭 1 좌측 목록 + 분류/타겟 필터 | `audio list [--category all\|bgm\|sfx\|ambient] [--target-type all\|...] [--json]` |
| 단건 상세 조회 | 서브탭 1 좌측 항목 선택 → 우측 상세 폼 | `audio show --id <audio_id> [--json]` |
| 타겟 후보(맵/보스/상태) 목록 조회 | 타겟 유형 변경 시 후보 리스트 자동 갱신 | `audio targets --type map\|boss\|state [--json]` |
| 신규 음원 업로드 (영문명 정규화 복사 + 등록) | `+ 신규 음원 업로드` 버튼 | `audio upload --file <파일> --category bgm\|sfx\|ambient --name "<한글 곡명>" --filename <영문파일명.ogg> [--id <ID>] [--target-type <유형>] [--targets id1,id2] [--desc "<설명>"] [--volume 0.8] [--loop\|--no-loop] [--overwrite] [--json]` |
| 기존 `assets/music/` 파일 등록(및 영문명 변경) | — | `audio register --path <assets/music/...> --name "<한글 곡명>" [--filename <영문파일명.ogg>] [--target-type ...] [--targets ...] [--desc "..."] [--json]` |
| 메타데이터 수정 & 파일명 동기화 변경 | 서브탭 1 우측 폼 수정 → `메타데이터 저장` | `audio update --id <audio_id> [--category ...] [--name "<한글 곡명>"] [--filename <새영문파일명.ogg>] [--no-rename-file] [--target-type ...] [--targets id1,id2] [--desc "<설명>"] [--volume 0.8] [--loop\|--no-loop] [--json]` |
| 오디오 항목 등록 삭제 | `등록 삭제` 버튼 | `audio delete --id <audio_id> [--delete-file] [--json]` |
| 미등록 음원 파일 스캔 | `미등록 파일 스캔` 버튼 | `audio scan [--json]` |
| 오디오·분기 규칙 무결성 검사 | `무결성 검사` 버튼 | `audio verify [--json]` |
| **상태별 BGM 분기 규칙 목록 조회** | 서브탭 2 좌측 우선순위 규칙 테이블 | `audio rule-list [--json]` |
| **상태별 BGM 교체 / 분기 규칙 생성·수정** | 서브탭 2 `재생할 BGM 선택` 드롭다운 또는 `+ 새 음원 업로드 후 바로 적용` → `상태 BGM 규칙 저장` | `audio rule-set --id <rule_id> [--track <track_id\|"">] [--label "..."] [--condition captain_alerted\|guard_chasing\|world_flag\|world_flag_absent\|boss_active\|map_default\|screen] [--priority N] [--maps id1,id2] [--world-flag <flag>] [--target-monster <id>] [--transition 0.0] [--enable\|--disable] [--desc "..."] [--json]` |
| **상태별 BGM 분기 규칙 삭제** | 서브탭 2 `규칙 삭제` 버튼 | `audio rule-delete --id <rule_id> [--json]` |
| **외부 음원 프로젝트용 계약 컨텍스트 내보내기** | 서브탭 3 `계약 컨텍스트 갱신` 버튼 | `audio export-contract [--out-dir contracts/audio] [--json]` |
| **GameAudioForge 브릿지 경로 설정 / 조회** | 서브탭 3 상단 `GameAudioForge 수신 폴더` + `찾아보기...` + `경로 저장` | `audio bridge-set --peer-dir <GAF수신폴더> [--local-inbox audio_inbox] [--model-id ...] [--json]` / `audio bridge-show [--json]` |
| **음원 제작 요청 작성·편집·삭제 / `gaf_batch_v1` 미리보기·발송** | 서브탭 3 미배정 BGM 빠른 템플릿 채우기 · 요청서 폼 편집 · `JSON 미리보기` · `gaf_batch_v1 저장...` · `GameAudioForge로 발송` | `audio req-add ...` / `audio req-list [--status ...]` / `audio req-delete --id <AUD-001>` / `audio req-export-gaf [--out <경로>] [--mark-sent] [--json]` |
| **수신함(`audio_inbox/`) 대기 목록 조회 · 일괄 반입** | 서브탭 3 하단 수신함 테이블 + `Dry-Run 검증` / `수신함 일괄 반입` | `audio inbox-list [--json]` / `audio inbox-import [--batch <이름>] [--overwrite] [--dry-run] [--no-archive] [--json]` |
| **임의 폴더 납품 번들 일괄 검증·반입** | 서브탭 3 `임의 폴더 직접 반입...` 버튼 | `audio import-bundle --dir <번들폴더> [--manifest auto\|<파일>] [--overwrite] [--dry-run] [--no-refresh-contract] [--json]` |

### CLI 예시
```powershell
python tools/designer_tool.py audio list --json
python tools/designer_tool.py audio rule-list
# 포졸 추격 상태와 포두 대장 전파 상태의 BGM을 각각 별도 트랙으로 즉시 교체 (0.0초 무지연 전환)
python tools/designer_tool.py audio rule-set --id hanyang_guard_chase --track bgm_chase_custom --transition 0.0 --json
python tools/designer_tool.py audio rule-set --id hanyang_captain_alert --track bgm_captain_duel --transition 0.0 --json
# GameAudioForge 브릿지 연동: 요청 등록 -> gaf_batch_v1 발송 -> audio_inbox/ 수신 반입
python tools/designer_tool.py audio bridge-set --peer-dir C:\Users\...\GameAudioForge\inbox\jangbaek --json
python tools/designer_tool.py audio req-add --id bgm_pocheon_ridge --name "축석령의 바람" --category bgm --prompt "Korean mountain pass daegeum flute" --target-type map --targets map_pocheon --json
python tools/designer_tool.py audio req-export-gaf --mark-sent --json
python tools/designer_tool.py audio inbox-list --json
python tools/designer_tool.py audio inbox-import --dry-run --json
python tools/designer_tool.py audio inbox-import --json
python tools/designer_tool.py audio verify --json

# Windows 원클릭 배치 파일 (프로젝트 루트에서 더블클릭 또는 터미널 실행)
.\audio_send_requests.bat               # 계약 갱신 -> pending 요청 확인 -> GameAudioForge 폴더로 gaf_batch_v1 발송 (--mark-sent)
.\audio_send_requests.bat --status sent # 이미 발송된(sent) 미완료 요청만 재발송할 때
.\audio_import_inbox.bat                # audio_inbox/ 조회 -> Dry-Run 검증 -> 정식 반입(_imported 보관) -> audio verify + validate
```
