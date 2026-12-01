# 아트 검토 스테이징 디렉토리 (`art_staging/`)

이 디렉토리는 **`[아트 모드]`**에서 생성·교체한 아트 시안(기본 3안: `A / B / C`)을 정식 게임 리소스(`assets/`)로 확정하기 전에 **사용자가 눈으로 비교하고 피드백을 주고받는 로컬 전용 검토 공간**입니다.

- `.gitignore`에 의해 이 안내 파일(`README.md`)을 제외한 모든 하위 세션 폴더와 시안 PNG는 Git에 커밋되지 않습니다.
- `CMakeLists.txt`의 `SyncRuntimeAssets` 미러링 대상(`assets/`)과 분리되어 있어, 미확정 시안이 게임 빌드 폴더(`build/Release/`)에 섞이지 않습니다.

## 세션 디렉토리 구조
```text
art_staging/
└── <session_id>/              # 예: 20261202_monster_tiger
    ├── manifest.json          # 대상 Art ID, 카테고리, 목표 규격, 프롬프트·피드백 이력, 후보 목록, 상태
    ├── preview_sheet.png      # 후보들을 체커보드 배경 + 라벨 + 1x/2x 비교로 자동 합성한 컨택트 시트
    ├── v1_A.png               # 1차 후보 A (후처리된 RGBA PNG)
    ├── v1_B.png               # 1차 후보 B
    ├── v1_C.png               # 1차 후보 C
    └── v2_A.png               # 피드백 반영 2차 후보
```

## CLI 기본 흐름 (`tools/designer_tool.py art-stage`)
```powershell
# 1. 검토 세션 생성
python tools/designer_tool.py art-stage create --id monster_tiger --category monsters --art-id 207 --name mountain_tiger --size 160x40 --concept "백두 산군 호랑이 HD-2D" --json

# 2. 시안 후보 추가 (preview_sheet.png 자동 갱신)
python tools/designer_tool.py art-stage add --session monster_tiger --label v1_A --file <생성PNG> --prompt "..." --json
python tools/designer_tool.py art-stage add --session monster_tiger --label v1_B --file <생성PNG> --prompt "..." --json
python tools/designer_tool.py art-stage add --session monster_tiger --label v1_C --file <생성PNG> --prompt "..." --json

# 3. 검토 세션 조회
python tools/designer_tool.py art-stage list --json
python tools/designer_tool.py art-stage show --session monster_tiger --json

# 4. 최종 선택 후보를 정식 assets/로 승격 (세션 폴더는 approved 상태로 유지)
python tools/designer_tool.py art-stage approve --session monster_tiger --candidate v1_B --overwrite --json

# 5. 필요 시 수동 정리
python tools/designer_tool.py art-stage discard --session monster_tiger --json
python tools/designer_tool.py art-stage clean --status approved --json
```
