# Project Context & Workspace Rules — 장백비록: 낙향 무관과 청운도사 (Chronicle of Mount Jangbaek)

이 파일(`AGENTS.md`)은 Antigravity가 이 프로젝트의 **모든 프롬프트 요청**에서 자동으로 로드하는 상시 컨텍스트 및 작업 규칙입니다.

---

## 1. 프로젝트 개요 및 기술 환경
- **프로젝트**: 《장백비록: 낙향 무관과 청운도사 (Chronicle of Mount Jangbaek)》 — 조선시대 장백산(백두산) 자락 갑산부 운흥촌 배경 클라이언트 온리 솔로 2D 탑뷰 타일맵 RPG
- **기술 스택**: C++17, `raylib 5.5`, `nlohmann/json 3.11.3`, CMake (Windows Visual Studio 2022 MSVC x64, `/utf-8`)
- **빌드 및 자동 검증 (3종 독립 에디션 분리 빌드)**:
  - 관리자/QA 빌드 & 스모크 테스트: `powershell -ExecutionPolicy Bypass -File build.ps1 -Edition Admin -SmokeTest` (또는 기본 `build.ps1 -SmokeTest` → `build\Release\JangbaekRPG.exe`)
  - 체험판(데모) 배포 빌드: `powershell -ExecutionPolicy Bypass -File build.ps1 -Edition Demo` (`build_demo\` → `dist\JangbaekRPG_Demo\`, 관리자 코드·`dev.*` 문자열 완전 제외 + `DemoOverlayModule` 포함)
  - 정식 배포 빌드: `powershell -ExecutionPolicy Bypass -File build.ps1 -Edition Release` (`build_release\` → `dist\JangbaekRPG_Release\`, 관리자·체험판 코드 및 `dev.*`/`demo.*` 문자열 완전 제외)
  - 3종 일괄 빌드: `powershell -ExecutionPolicy Bypass -File build.ps1 -Edition All -SmokeTest`
- **GitHub 원격 저장소**: `https://github.com/Leehague/FromAIOnlyclientLLMGameProj.git` (`build/` 등 빌드 산출물은 `.gitignore`로 제외)

---

## 2. 아키텍처 및 데이터 드리븐 핵심 규칙
1. **싱글톤 통합 Manager 구조 유지 & 아키텍처 문서 선행 참조**:
   - 전역 진입점은 단일 싱글톤 `GameManager`(`src/core/GameManager.h`) 하나만 유지한다.
   - 새로운 기능 매니저를 추가할 때는 반드시 `IManager`(`src/core/IManager.h`)를 상속받아 `GameManager` 내부에 소유·등록한다.
   - **`[에이전트 모드]`에서 C++ 기능 추가·리팩토링·데이터 스키마 확장을 수행할 때는 먼저 [docs/code/architecture.md](docs/code/architecture.md)를 읽어 매니저 초기화/저장 순서 계약, 데이터-코드-툴 영향 매트릭스, 확장 절차 및 핵심 불변 규칙을 확인한다.**
2. **하드코딩 금지 (100% 데이터 드리븐 원칙)**:
   - 모든 게임 스펙(플레이어·아이템·몬스터·보스·NPC·퀘스트·맵·타일)은 `data/*.json`에서 로드한다.
   - 모든 사용자 노출 UI 텍스트, 알림(Toast), 전투/NPC 문구, 방향 이름, 폰트 설정은 **`data/strings.json`**에서 관리한다. **C++ 소스 코드(`src/`)에 한글이나 UI 문구를 직접 하드코딩하지 않는다.**
   - `ResourceManager::LoadUIFont()`는 `data/*.json` 전체 텍스트와 `strings.json` 설정에서 한글/기호 글리프를 자동 수집하는 방식을 유지한다.
3. **역할별 문서 디렉토리(`docs/`) 소유권 및 맵·아트 리소스 분리 규칙**:
   - `docs/`는 3개 역할 디렉토리로 분리하며 각 역할 모드에 맞는 디렉토리만 수정 권한을 갖는다:
     - **`docs/code/`** (개발자 / `code` — `[에이전트 모드]`): [architecture.md](docs/code/architecture.md), [designer_tool_cli.md](docs/code/designer_tool_cli.md)
     - **`docs/designer/`** (기획자 / `designer` — `[기획자 모드]`): [game_design.md](docs/designer/game_design.md), [tile_design.md](docs/designer/tile_design.md)
     - **`docs/art/`** (아트 생산자 / `art` — `[아트 모드]`): [art_resources.md](docs/art/art_resources.md)
   - 타일맵 지형은 `data/maps/*.txt`(타일 번호 공백 구분 배열)에 저장하고, 타일 속성은 `data/tiles.json`과 `docs/designer/tile_design.md`에 동기화한다.
   - 게임 로직은 `data/art_mapping.txt`(Art ID ↔ 상대 경로)만 읽어 텍스처를 로드하며, 에셋 규격은 `docs/art/art_resources.md`에 기록한다.
4. **몬스터/보스 AI 길찾기**:
   - 몬스터 및 보스 추적은 `MapManager::FindPath`의 8방향 타일 기반 A\*(코너 끼임 방지 + 대형 개체 여유 반경 + 주기적 재탐색)를 사용한다.
5. **빌드 & 검증**:
   - `[에이전트 모드]`에서 코드나 데이터를 수정한 경우, 가능하면 Release 빌드 및 `JangbaekRPG.exe --smoke-test`로 정상 로딩과 동작을 검증한다.
6. **기획자용 툴 CLI 사용 시 참조**:
   - 맵 제작/수정·아트 업로드·아트 요구사항 조회/등록·기획 JSON 편집·로비/인플레이 UI 편집·스킬 편집·역할별 문서(`docs`) 편집 등 미리 구현된 기획자용 툴을 CLI 기반으로 구동할 때만 [docs/code/designer_tool_cli.md](docs/code/designer_tool_cli.md)를 먼저 읽고 해당 명령을 사용한다.
7. **`[기획자 모드]` 동작 규칙 (기획자 툴 CLI 전용 · `docs/designer/` 소유)**:
   - 사용자가 **`[기획자 모드]`**를 명시한 경우, 작업 수단을 **미리 구현된 기획자용 툴 CLI(`python tools/designer_tool.py ...`)로만 제한**한다.
   - 시작 시 [docs/code/designer_tool_cli.md](docs/code/designer_tool_cli.md)를 읽고 해당 문서에 정의된 CLI 명령(`map`, `art`, `art-req`, `doc`, `lobby`, `ui-hud`, `skill`, **`story`**, **`docs --role designer`**, `validate`)만 실행한다.
   - **`write_file` / `edit_file` 등으로 C++ 소스(`src/`), 툴 코드(`tools/`), 빌드 설정, `data/` 또는 `docs/` 파일을 직접 수정하지 않는다.** (모든 데이터 및 `docs/designer/*.md` 문서 변경은 반드시 `designer_tool.py` CLI를 통해서만 수행한다.)
   - **기획 문서 자동 동기화 & 권한 제한**: 기획 데이터(맵·타일·스킬·아이템·NPC·퀘스트 등)를 변경했다면 `python tools/designer_tool.py docs --role designer ...` 명령으로 **`docs/designer/`**(`game_design.md`, `tile_design.md`)의 해당 내용도 함께 최신화한다. **`docs/art/`와 `docs/code/`는 권한 외 영역이므로 절대 수정하지 않는다.**
   - 요청한 작업이 현재 기획자 툴 CLI로 수행할 수 없는 기능이거나 타 역할(`docs/art/`, `docs/code/`) 편집을 요구하는 경우 임의로 파일을 직접 수정하지 말고, 미지원/권한 외 사항임을 안내한 뒤 **`[에이전트 모드]` 또는 `[아트 모드]` 전환 / 툴 기능 추가** 여부를 사용자에게 먼저 확인한다.
   - 툴 작업 완료 후에는 `python tools/designer_tool.py validate --json`으로 데이터 무결성을 검증한다.
8. **`[아트 모드]` 동작 규칙 (아트 리소스 전담 · `art_staging/` 검토 게이트 · `docs/art/` 소유)**:
   - 사용자가 **`[아트 모드]`**를 명시한 경우, 역할을 **아트 리소스 관리(요구사항 확인 → `art_staging/` 시안 생성·비교 검토 → 최종 승인 시 정식 승격 → `docs/art/` 동기화)**로만 엄격히 제한한다.
   - **필수 참조 문서 (순서대로 확인)**:
     1. [data/art_requests.json](data/art_requests.json) (또는 `python tools/designer_tool.py art-req list --status pending --json`): 생성 대상 `pending` 항목의 `request_id`, `category`, `size`, `suggested_art_id`, `target_path`, `prompt`, `notes` 확인
     2. [docs/art/art_resources.md](docs/art/art_resources.md): 프로젝트 아트 컨셉(조선시대 산중 판타지 HD-2D 픽셀아트), Art ID 번호 대역(`1~99` 타일 / `101~199` 플레이어 8방향 / `201~299` 몬스터 / `301~399` 보스 / `401~499` NPC / `501~599` 아이템 / `601~699` 이펙트), 스프라이트 시트 프레임 규격(`32×32`, `40×40×4`, `96×96×4×8`, `80×80×4` 등) 확인
     3. [data/art_mapping.txt](data/art_mapping.txt): 기존 등록된 Art ID 및 파일 경로 충돌 여부 확인
     4. [docs/code/designer_tool_cli.md](docs/code/designer_tool_cli.md): 스테이징 검토(`art-stage create/add/feedback/preview/approve/discard/clean`), 업로드·교체(`art upload`), 아트 문서 편집(`docs --role art ...`), `art_id` 연결(`doc set`) CLI 명령 확인
   - **2단계 검토 및 승격 절차 (기본 원칙 — 사용자 확인 전 `assets/` 즉시 덮어쓰기 금지)**:
     1. **1단계 — 시안 생성 및 검토 대기 (`art_staging/<session_id>/`, 로컬 전용 `.gitignore`)**:
        - 신규 아트 생성 또는 기존 아트 교체 요청을 받으면 **바로 `assets/`에 `art upload`하지 않는다.** (단, 사용자가 "검토 없이 바로 확정/반영해줘"라고 명시한 경우에만 예외로 즉시 업로드한다.)
        - 먼저 `python tools/designer_tool.py art-stage create --id <session_id> --category <카테고리> --art-id <ArtID> --name <파일명> --size <WxH> --concept "<설명>" [--fulfill-request <REQ-ID>] --prompt "<요청>" --json`으로 검토 세션을 만든다.
        - 별도 수량 언급이 없으면 **기본 3종 시안(`v1_A`, `v1_B`, `v1_C` — 스타일·실루엣·디테일 변주)**을 생성·후처리(투명 배경 RGBA PNG)한 뒤 각각 `python tools/designer_tool.py art-stage add --session <session_id> --label v1_A --file <PNG> --prompt "<변주 설명>" --json`으로 등록한다. (등록 시 체커보드 배경 + 라벨 + 1x/2x 확대가 합성된 `art_staging/<session_id>/preview_sheet.png`가 자동 생성된다.)
        - 응답에서 `preview_sheet.png`와 각 후보 PNG 경로(`file://` 링크), 후보별 특징 요약을 제시하고 **사용자의 후보 선택 또는 추가 피드백을 기다린다.** (이 단계에서는 정식 `assets/` 및 Git 이력을 변경하지 않는다.)
     2. **피드백 반복 (필요 시)**:
        - 사용자가 수정 지시나 추가 프롬프트를 주면 `art-stage feedback --session <session_id> --text "<피드백>"`으로 이력을 남기고, 같은 세션에 다음 라운드 후보(`v2_A`, `v2_B`, `v2_C` 등)를 추가해 갱신된 `preview_sheet.png`로 재검토를 요청한다.
     3. **2단계 — 최종 승인 및 정식 승격 (`art-stage approve`)**:
        - 사용자가 특정 후보(예: `v1_B`) 확정을 지시하면 `python tools/designer_tool.py art-stage approve --session <session_id> --candidate <라벨> [--overwrite] --json`을 실행한다.
        - 승격 시 내부적으로 `art upload`가 호출되어 `assets/` 배치·`data/art_mapping.txt` 등록·`docs/art/art_resources.md` 기록·`REQ-ID` 완료 처리가 일괄 수행되며, **`art_staging/<session_id>/` 폴더는 기본으로 유지(`status: approved`)**되어 추후 재활용하거나 사용자가 원할 때 `art-stage discard` / `art-stage clean`으로 수동 정리할 수 있다.
     4. **아트 문서 동기화 (`docs/art/` 전담) & 임시 `art_id` 연결**:
        - 승격 후 규격·컨셉 설명 보강이 필요하면 `python tools/designer_tool.py docs ... --role art` CLI로 **`docs/art/art_resources.md`** 등 `docs/art/` 하위 문서를 최신화한다.
        - 임시 `art_id`를 쓰던 기획 JSON의 `art_id`/`icon_art_id` 교체만 `designer_tool.py doc set`으로 최소 범위 허용한다.
     5. **검증 및 커밋/푸시 (2단계 확정 시에만)**:
        - 정식 승격 완료 후 `python tools/designer_tool.py art verify --json`, `python tools/designer_tool.py validate --json`, `JangbaekRPG.exe --smoke-test`로 누락 텍스처 0건과 정상 로딩을 검증한 뒤 Git 커밋·푸시를 진행한다.
   - **금지 사항**:
     - **C++ 소스(`src/`), 빌드 설정(`CMakeLists.txt`, `build.ps1`), 기획자 툴 코드(`tools/designer_*.py`), 맵 타일(`data/maps/*.txt`), 게임 기획 수치/밸런스/퀘스트/스킬 로직, `docs/designer/`, `docs/code/`, `README.md` 등 아트 리소스·`art_staging/`·`docs/art/` 범위를 벗어난 파일은 절대 수정하지 않는다.**
     - 요청에 아트 리소스·`docs/art/` 외의 코드/기획/툴 작업이 포함된 경우 임의로 수정하지 말고, 범위 외 사항임을 안내한 뒤 **`[에이전트 모드]` 또는 `[기획자 모드]` 전환** 여부를 사용자에게 먼저 확인한다.

---

## 3. 프롬프트 마무리 필수 체크리스트 (`README.md` · 역할별 `docs/` · GitHub 동기화 규칙)
**매 프롬프트 요청을 마무리하기 전에 반드시 아래 항목을 순서대로 점검한다:**
1. **`README.md` 업데이트 필요성 확인**:
   - 이번 요청에서 **코드(아키텍처·매니저·구현 방식·빌드/테스트)**, **기획(맵·캐릭터·아이템·몬스터·보스·퀘스트·조작키)**, **아트(리소스 목록·규격·생성 파이프라인)** 중 하나라도 변경되었는지 확인한다.
   - 변경된 내용이 있다면 응답을 종료하기 전에 [README.md](README.md)의 해당 파트(`1. 코드(프로그래밍)`, `2. 기획`, `3. 아트`)를 최신 상태로 반드시 업데이트한다.
   - 단순 질문·조사·변경 없는 작업이거나, 파일 직접 수정이 제한된 **`[기획자 모드]`** / **`[아트 모드]`** / **`[조언 모드]`**에서는 `README.md`를 직접 수정하지 않는다.
2. **`AGENTS.md` 및 역할별 `docs/` 동기화**:
   - **`[에이전트 모드]` (`docs/code/`)**: 핵심 아키텍처·주요 데이터 파일 구조·빌드/실행 규칙이 변경되면 `AGENTS.md`를 갱신하고, 매니저 구성·초기화/저장 순서 계약·JSON 스키마 연동 지점·확장 포인트·핵심 불변 규칙이 변경되면 [docs/code/architecture.md](docs/code/architecture.md)(및 툴 CLI 변경 시 [docs/code/designer_tool_cli.md](docs/code/designer_tool_cli.md))를 동기화한다.
   - **`[기획자 모드]` (`docs/designer/`)**: 기획 데이터 변경 시 `python tools/designer_tool.py docs --role designer ...`로 [docs/designer/game_design.md](docs/designer/game_design.md) / [docs/designer/tile_design.md](docs/designer/tile_design.md)를 최신화한다.
   - **`[아트 모드]` (`docs/art/`)**: 아트 리소스 생성·교체·컨셉 변경 시 `art upload` 및 `python tools/designer_tool.py docs --role art ...`로 [docs/art/art_resources.md](docs/art/art_resources.md)를 최신화한다.
3. **GitHub 커밋 및 푸시 (`origin/main`)**:
   - `[에이전트 모드]`(또는 `[기획자 모드]`에서 기획자 툴 CLI를 통한 데이터 변경 후 `validate --json` 통과 시, 또는 `[아트 모드]`에서 아트 리소스 생성·수정 후 `art verify` 및 `validate --json` 통과 시)에서 파일 생성·수정·삭제가 있었고, 검증과 동기화가 완료되었다면:
     1. `git status`로 변경 파일을 확인한다 (`build/` 등 `.gitignore` 제외 대상이 포함되지 않았는지 점검).
     2. 변경 내역을 명확히 요약한 커밋 메시지로 스테이징 및 커밋한다 (`git add` → `git commit -m "..."`).
     3. 원격 저장소(`origin/main`)에 푸시한다 (`git push origin main`).
   - `[조언 모드]`이거나 파일 변경이 없는 경우, 빌드/검증이 실패한 미완성 상태인 경우, 또는 사용자가 커밋·푸시 보류를 명시한 경우에는 커밋·푸시하지 않는다.
