# 아트 리소스 명세서 (Art Resource Specification)

본 문서는 《산중비록: 도깨비 숲의 검객 (Joseon Mountain Chronicle)》의 모든 2D 픽셀아트 리소스의 **고유 번호(Art ID)**, **저장 경로**, **픽셀 규격**, **프레임 구조**, **조선시대 산중 판타지 컨셉**을 정의한다.  
게임 엔진(`ResourceManager`)은 본 문서를 기준으로 관리되는 번호-경로 매핑 파일 [`data/art_mapping.txt`](../../data/art_mapping.txt)만 읽어 모든 텍스처를 메모리에 로드한다.

---

## 1. 프로젝트 아트 컨셉 및 번호 대역 규칙

- **전체 비주얼 컨셉**: **조선시대 산중 판타지 HD-2D 탑뷰 픽셀아트**
  - 청운골 산중 마을(전통 기와 한옥·초가집·황토 흙담·약수 우물·소나무·약초 꽃밭), 태백 산길 대숲·계곡·장승 관문, 도깨비굴·화귀 용암동굴의 흑요석 산성과 화염 대비를 표현한다.
  - 플레이어(`96×96 → 48×48`), 마을 NPC 8종(`80×80 → 40×40`), HD-2D 몬스터(`80×80 → 40×40`), 보스(`160×160 → 80×80`)는 카메라 2배 줌(`zoom=2.0f`)에서 1:1 픽셀 밀도를 확보하도록 원본 셀(`frame_width/height`, `frame_size`)과 월드 표시 크기(`render_width/height`, `render_size`)를 분리해 운용한다.
  - 캐릭터는 갓·도포·환도의 조선 검객과 마을 주민(이장·보부상·산포수·청운 도사·대장장이·산사 노승·주모·신비의 연못)으로 구성하며, 적은 한국 산짐승(다람쥐·산꿩·산여우·산늑대·백두 산군 호랑이)과 조선 설화 괴물(불도깨비·방망이 도깨비·화귀·타락 화귀·대도깨비 왕 쇠뿔)로 통일한다.
- **투명 배경 및 필터**: 모든 캐릭터·몬스터·NPC·아이템·이펙트는 투명 배경 PNG(`RGBA`)로 저장하며, 엔진은 `TEXTURE_FILTER_POINT`(도트 선명 유지)를 적용한다.

| 번호 대역 | 카테고리 | 저장 디렉토리 |
| :---: | :--- | :--- |
| `1 ~ 99` | 지형 타일 (Tiles) | `assets/tiles/` |
| `101 ~ 199` | 플레이어 8방향 맨손 베이스 스프라이트 시트 | `assets/characters/` |
| `201 ~ 299` | 필드 몬스터 스프라이트 시트 | `assets/monsters/` |
| `301 ~ 399` | 보스 몬스터 스프라이트 시트 | `assets/boss/` |
| `401 ~ 499` | NPC 스프라이트 시트 | `assets/npcs/` |
| `501 ~ 599` | 아이템 아이콘 및 무기 소켓 스프라이트 | `assets/items/` |
| `601 ~ 699` | 전투 이펙트 / 투사체 / 화폐 UI 아이콘 | `assets/effects/` |

---

## 2. 플레이어 8방향 베이스 & 장비 외형 연동 규격 (`101 ~ 107`)

- **HD-2D 시트 크기 & 월드 표시 분리**: `384 × 768` px (원본 셀 `96 × 96` px, **4열(프레임) × 8행(방향)** / 월드 표시 `render_width: 48, render_height: 48` — 카메라 2배 줌에서 1:1 픽셀 밀도)
- **행(Row) 인덱스 = `Direction8`**:
  - `Row 0`: 남 (Down, ↓) / `Row 1`: 서남 (DownLeft, ↙) / `Row 2`: 서 (Left, ←) / `Row 3`: 서북 (UpLeft, ↖)
  - `Row 4`: 북 (Up, ↑) / `Row 5`: 동북 (UpRight, ↗) / `Row 6`: 동 (Right, →) / `Row 7`: 동남 (DownRight, ↘)
- **맨손 베이스 원칙 (무기 분리 & 수동 손 소켓)**:
  - 플레이어 시트(`101~107`)에는 **물리적인 칼·무기·칼집을 그리지 않는다.** 장착한 무기는 런타임에 `EntityManager::RenderPlayer()`가 `data/weapon_sockets.json`(기획자 툴 탭 8 `무기 손 소켓` 편집기 연동)의 시트별 8방향 × 4프레임 손 소켓 좌표·각도·Z-Order에 맞춰 `503~512` 무기 스프라이트를 동적으로 부착한다.
- **HSV 색상대역 방어구 팔레트 스왑 & 검기 재채색 (`ResourceManager` GLSL 330 셰이더 호환)**:
  - 다단계 명암을 지닌 HD-2D 픽셀아트의 음영을 그대로 보존하기 위해 셰이더가 3개 HSV 색상대역을 연속 리매핑한다:
    1. **도포 청색 대역** (`Hue 0.53 ~ 0.72`, `Sat >= 0.28`): 원픽셀 명도(`Val`)로 어두운면·기본면·밝은면 3단 램프를 보간해 방어구 장착 시 플레이어 전체 시트의 도포 음영을 자동 변환한다.
    2. **허리띠 진홍 대역** (`Hue <= 0.055 || Hue >= 0.92`, `Sat >= 0.48`): 저채도 피부·얼굴 홍조와 자연 분리되어 허리띠 색상만 방어구 띠 색(`sash`)으로 치환된다.
    3. **검기 시안 대역** (`Hue 0.46 ~ 0.57`, `Val >= 0.65`): 공격 시트(`105`, `106`)의 내장 시안(`#82E4FF`) 검기 궤적을 장착 무기별 `slash_tint`로 실시간 재채색한다.
- **무기 소켓용 아이콘 정렬 규격 (`503`, `504`, `505`, `510`, `512`)**:
  - `32 × 32` px 투명 배경에 **좌하단(손잡이) → 우상단(칼끝, `-45°` 대각선)** 방향으로 통일해 배치한다.

---

## 3. 전체 아트 리소스 목록 (총 61종 PNG)

### 3.1 지형 타일 (`1 ~ 18`) — 단일 타일 `32 × 32` px (18종)
| Art ID | 경로 | 규격 | 아트 컨셉 (조선 산중 배경) |
| :---: | :--- | :---: | :--- |
| `1` | `assets/tiles/tile_00_grass.png` | 32×32 | 태백산 산중 초원 풀밭 + 잔디 결 질감 |
| `2` | `assets/tiles/tile_01_dirt_path.png` | 32×32 | 황토빛 산길 흙바닥 + 잔자갈 디테일 |
| `3` | `assets/tiles/tile_02_cobblestone.png` | 32×32 | 청운골 한옥 돌마당 및 마을 중앙 광장 석재 바닥 |
| `4` | `assets/tiles/tile_03_dungeon_floor.png` | 32×32 | 도깨비굴·용암동굴의 어두운 청회색 동굴 석판 |
| `5` | `assets/tiles/tile_04_red_carpet.png` | 32×32 | 금장 테두리 진홍색 도깨비 제단 융단 및 가옥 문턱 깔개 |
| `6` | `assets/tiles/tile_05_bridge.png` | 32×32 | 계곡물·하천·용암 위 조선 목재 널다리 판자 + 난간 |
| `7` | `assets/tiles/tile_06_tree.png` | 32×32 | 짙푸른 솔잎 수관과 굵은 적갈색 줄기의 소나무 고목 |
| `8` | `assets/tiles/tile_07_house_wall.png` | 32×32 | 목조 기둥·회벽·한지 격자창이 어우러진 조선 한옥 흙담 벽 |
| `9` | `assets/tiles/tile_08_house_roof.png` | 32×32 | 먹빛 수키와·암키와 골과 처마선이 살아있는 전통 한옥 기와 지붕 |
| `10` | `assets/tiles/tile_09_dungeon_wall.png` | 32×32 | 거친 흑요석·현무암 질감의 산성 돌벽 및 동굴 기둥 |
| `11` | `assets/tiles/tile_10_water.png` | 32×32 | 맑은 청록빛 산골 계곡물 + 잔잔한 흰 물결 |
| `12` | `assets/tiles/tile_11_lava.png` | 32×32 | 화귀 분지와 용암동굴의 검붉은 현무암 위 이글거리는 용암 |
| `13` | `assets/tiles/tile_12_flower_grass.png` | 32×32 | 산약초와 노란·분홍 산야생화가 핀 채집 가능 약초 꽃밭 |
| `14` | `assets/tiles/tile_13_fountain.png` | 32×32 | 맑은 영수가 솟는 청운골 돌우물(약수터) |
| `15` | `assets/tiles/tile_14_portal_field.png` | 32×32 | 푸른 영기가 감도는 조선 나무 장승 산길 관문 |
| `16` | `assets/tiles/tile_15_portal_boss.png` | 32×32 | 진홍빛 도깨비불 요기가 서린 도깨비굴·용암동굴 결계문 |
| `17` | `assets/tiles/tile_16_thatch_roof.png` | 32×32 | 용마름·고삿줄·3단 볏짚 경사와 처마를 살린 조선 초가집 짚 지붕 |
| `18` | `assets/tiles/tile_17_thatch_wall.png` | 32×32 | 황토 흙벽·목조 기둥·소박한 격자창·막돌 기단의 조선 초가집 벽 |

### 3.2 플레이어 8방향 맨손 베이스 스프라이트 (`101 ~ 107`) — `384 × 768` px (HD-2D 96×96, 월드 48×48, 7종)
| Art ID | 경로 | 규격 | 아트 컨셉 (조선 산중 검객 맨손 베이스 HD-2D) |
| :---: | :--- | :---: | :--- |
| `101` | `assets/characters/player_idle.png` | 384×768 | 조선 검객 대기 8방향 4프레임 HD-2D (96×96, 비무장, HSV 팔레트 스왑 대응) |
| `102` | `assets/characters/player_walk.png` | 384×768 | 조선 검객 걷기 8방향 4프레임 HD-2D (96×96, 비무장, HSV 팔레트 스왑 대응) |
| `103` | `assets/characters/player_attack.png` | 384×768 | 조선 검객 공격 1타(순수 동작) 8방향 4프레임 HD-2D (96×96, 비무장, HSV 대응) |
| `104` | `assets/characters/player_roll.png` | 384×768 | 조선 검객 뇌려타곤 구르기 8방향 4프레임 HD-2D (96×96, 비무장 전방 구르기) |
| `105` | `assets/characters/player_attack_ki.png` | 384×768 | 조선 검객 공격 2타(검기 포함) 8방향 4프레임 HD-2D (96×96, 비무장 + 시안 검기 HSV 연동) |
| `106` | `assets/characters/player_attack_draw.png` | 384×768 | 조선 검객 공격 3타(발도 검기) 8방향 4프레임 HD-2D (96×96, 낮은 자세 발도 대참격 + 시안 검기) |
| `107` | `assets/characters/player_dosul.png` | 384×768 | 조선 검객 도술 영창(수인) 8방향 4프레임 HD-2D (96×96, 비무장, HSV 팔레트 스왑 대응) |

### 3.3 필드 몬스터 (`201 ~ 209`) — HD-2D `320 × 80` px (80×80 × 4프레임, 월드 40×40, 9종)
| Art ID | 경로 | 규격 | 아트 컨셉 (태백산 산짐승 & 조선 도깨비 HD-2D) |
| :---: | :--- | :---: | :--- |
| `201` | `assets/monsters/squirrel.png` | 320×80 | **산다람쥐** — 갈색 등줄무늬와 풍성한 꼬리의 청운골 뒷산·산길 산다람쥐 HD-2D (80×80 × 4프레임) |
| `202` | `assets/monsters/fox.png` | 320×80 | **산여우** — 선명한 주홍 털·크림 배·풍성한 흰 끝 외꼬리의 태백산 붉은 산여우 HD-2D (80×80 × 4프레임) |
| `203` | `assets/monsters/fire_dokkaebi.png` | 320×80 | **불도깨비** — 쪽빛 피부·쌍뿔·조선 배자 차림으로 푸른 도깨비불을 띄운 조선 불도깨비 HD-2D (80×80 × 4프레임) |
| `204` | `assets/monsters/ember_wraith.png` | 320×80 | **화귀(불귀신)** — 긴 흑발·노란 안광·붉은 한복 자락 끝이 불타오르는 조선 전설 화귀 HD-2D (80×80 × 4프레임) |
| `205` | `assets/monsters/pheasant.png` | 320×80 | **산꿩(장끼)** — 에메랄드 목깃·화려한 금빛 점무늬 깃털·긴 쌍꼬리의 한국 장끼 HD-2D (80×80 × 4프레임) |
| `206` | `assets/monsters/mountain_wolf.png` | 320×80 | **산늑대** — 풍성한 은회색 목털과 날카로운 송곳니를 드러낸 태백산 산늑대 HD-2D (80×80 × 4프레임) |
| `207` | `assets/monsters/mountain_tiger.png` | 320×80 | **백두 산군 호랑이** — 에메랄드 안광·황금빛 줄무늬·굵은 흰 갈기의 위엄 있는 백두 호랑이 HD-2D (80×80 × 4프레임) |
| `208` | `assets/monsters/club_dokkaebi.png` | 320×80 | **방망이 도깨비** — 청동 피부·전통 도깨비 탈·붉은 허리띠와 금징 방망이를 든 조선 도깨비 HD-2D (80×80 × 4프레임) |
| `209` | `assets/monsters/fallen_ember_wraith.png` | 320×80 | **타락 화귀(아류 몬스터 예비 에셋)** — 불꽃 왕관과 검붉은 한복·소용돌이 화염 꼬리의 맹렬한 아류 화귀 HD-2D (80×80 × 4프레임) |

### 3.4 보스 몬스터 (`301`) — HD-2D `640 × 320` px (160×160 × 4열 × 2행, 월드 80×80, 1종)
| Art ID | 경로 | 규격 | 아트 컨셉 |
| :---: | :--- | :---: | :--- |
| `301` | `assets/boss/dokkaebi_king.png` | 640×320 | **대도깨비 왕 쇠뿔** — 옥관·거대 쌍뿔·호피 어깨털·금빛 부적 염주·금장 대방망이의 고대 산군 도사왕 HD-2D. 1행: 기본(1페이즈), 2행: 적염 요기 광폭화(2페이즈) |

### 3.5 마을 NPC (`401 ~ 408`) — `320 × 80` px (HD-2D 80×80 × 4프레임, 월드 40×40, 8종)
| Art ID | 경로 | 규격 | 아트 컨셉 (청운골 산중 마을 주민 & 영지 HD-2D) |
| :---: | :--- | :---: | :--- |
| `401` | `assets/npcs/npc_elder.png` | 320×80 | **청운골 이장 최노인** — 검은 갓·미색 두루마기·긴 흰 수염·나무 지팡이 HD-2D (80×80 × 4프레임) |
| `402` | `assets/npcs/npc_merchant.png` | 320×80 | **보부상 박서방** — 패랭이 밀짚모자·등짐 보따리·엽전 주머니·황토 조끼 HD-2D (80×80 × 4프레임) |
| `403` | `assets/npcs/npc_healer.png` | 320×80 | **신비의 연못** — 이끼 낀 원형 돌연못·에메랄드 영수 파동·연꽃과 금빛 영기 입자 HD-2D (80×80 × 4프레임) |
| `404` | `assets/npcs/npc_hunter.png` | 320×80 | **산포수 김덕수** — 털모자·산행 가죽옷·화승총을 든 노련한 조선 포수 HD-2D (80×80 × 4프레임) |
| `405` | `assets/npcs/npc_dosa.png` | 320×80 | **청운 도사** — 갓·구름무늬 옥색 도포·공중에 띄운 금빛 부적과 영기 반짝임 HD-2D (80×80 × 4프레임) |
| `406` | `assets/npcs/npc_blacksmith.png` | 320×80 | **대장장이 쇠돌이** — 붉은 머리띠·가죽 앞치마·무쇠 쇠망치를 든 장인 HD-2D (80×80 × 4프레임) |
| `407` | `assets/npcs/npc_monk.png` | 320×80 | **산사 노승** — 회색 장삼·진홍 가사·황금 석장을 쥔 자애로운 노승 HD-2D (80×80 × 4프레임) |
| `408` | `assets/npcs/npc_innkeeper.png` | 320×80 | **주모 월향** — 살구색 저고리·쪽빛 치마·흰 앞치마·막걸리 토기 항아리를 든 주모 HD-2D (80×80 × 4프레임) |

### 3.6 아이템 아이콘 & 무기 소켓 (`501 ~ 513`) — `32 × 32` px (13종)
| Art ID | 경로 | 규격 | 아트 컨셉 (조선 영약·무구·유물) |
| :---: | :--- | :---: | :--- |
| `501` | `assets/items/item_potion_hp.png` | 32×32 | 산삼을 달여 담은 도자기 약병 — 산삼 달임물 |
| `502` | `assets/items/item_potion_hi.png` | 32×32 | 금장 뚜껑의 백자 상급 영약 단지 — 천년 산삼고 |
| `503` | `assets/items/item_sword_iron.png` | 32×32 | 산포수·무사가 휴대하는 강철 단도 (`-45°` 무기 소켓 겸용) |
| `504` | `assets/items/item_sword_steel.png` | 32×32 | 조선 무관의 표준 은빛 환도 (`-45°` 무기 소켓 겸용) |
| `505` | `assets/items/item_sword_runic.png` | 32×32 | 푸른 벽사 문양과 별빛이 새겨진 보검 사인참사검 (`-45°` 무기 소켓 겸용) |
| `506` | `assets/items/item_armor_leather.png` | 32×32 | 움직임이 가벼운 소박한 미색 삼베·무명 도포 아이콘 |
| `507` | `assets/items/item_armor_knight.png` | 32×32 | 붉은 바탕에 구리·황동 못을 박은 조선 갑주 두정갑 아이콘 |
| `508` | `assets/items/item_armor_dragonscale.png` | 32×32 | 도깨비불을 막아내는 흑철 비늘 갑주 흑철 용린갑 아이콘 |
| `509` | `assets/items/item_sansin_jade.png` | 32×32 | 대도깨비 토벌의 증표인 청옥빛 영험한 산신령의 옥패 아이콘 |
| `510` | `assets/items/item_sword_ember.png` | 32×32 | 화귀의 붉은 불꽃이 서린 흑철 신검 적염 칠지도 (`-45°` 무기 소켓 겸용) |
| `511` | `assets/items/item_rice_cake.png` | 32×32 | 나무 접시 위 초록 쑥떡과 콩고물 — 도깨비 쑥떡 |
| `512` | `assets/items/item_staff_dosa.png` | 32×32 | 복숭아·대추나무에 노란 도술 부적을 감은 태을 목검 (`-45°` 무기 소켓 겸용) |
| `513` | `assets/items/item_robe_dosa.png` | 32×32 | 청운 무늬와 금빛 띠가 수놓인 청운 도사복 아이콘 |

### 3.7 전투 이펙트 및 UI 아이콘 (`601 ~ 605`) — `128 × 32` / `384 × 96` (4프레임) / `32 × 32` px (5종)
| Art ID | 경로 | 규격 | 아트 컨셉 |
| :---: | :--- | :---: | :--- |
| `601` | `assets/effects/fx_slash.png` | 128×32 | 장착 무기 `slash_tint`로 재채색되는 근접 검기 참격 호 (4프레임) |
| `602` | `assets/effects/fx_whirlwind.png` | 128×32 | 회풍참·도술 진법·경공 바람 파동 공용 원형 충격파 (4프레임) |
| `603` | `assets/effects/fx_fireball.png` | 128×32 | 도깨비불 부적·화귀 화염탄 회전 투사체 (4프레임) |
| `604` | `assets/effects/fx_coin.png` | 32×32 | 사각 구멍이 뚫린 황동빛 조선 상평통보 엽전 UI 아이콘 |
| `605` | `assets/effects/fx_dosul_fire.png` | 384×96 | **한자 `火` 원형 도술 결계진 이펙트 샘플** — 수묵·금박 회전 팔괘진 + 주홍 낙관풍 발광 `火` (96×96 × 4프레임) |

---

## 4. `[아트 모드]` 2단계 검토(`art_staging/`) 및 문서 동기화 절차

1. **요구사항 확인**: `python tools/designer_tool.py art-req list --status pending --json`
2. **1단계 — 시안 스테이징 (기본 3안 `v1_A/B/C`)**:
   ```powershell
   python tools/designer_tool.py art-stage create --id <세션ID> --category <카테고리> --art-id <ArtID> --name <파일명> --size <WxH> --concept "<설명>" --json
   python tools/designer_tool.py art-stage add --session <세션ID> --label v1_A --file <PNG경로> --prompt "<변주 설명>" --json
   ```
3. **2단계 — 최종 승인 및 정식 승격**:
   ```powershell
   python tools/designer_tool.py art-stage approve --session <세션ID> --candidate <라벨> [--overwrite] --json
   ```
4. **아트 문서 편집 (`docs/art/` 전담)**:
   ```powershell
   python tools/designer_tool.py docs write --role art --file art_resources.md --content-file <파일> --json
   ```
5. **필수 검증**: `python tools/designer_tool.py art verify --json` → `python tools/designer_tool.py validate --json` → `.\build\Release\JangbaekRPG.exe --smoke-test`

### 3.8 툴로 추가 업로드된 아트 리소스
| Art ID | 경로 | 규격 | 아트 컨셉 |
| :---: | :--- | :---: | :--- |
| `19` | `assets/tiles/tile_18_hanyang_road.png` | 32x32 | 한양 관아 돌길과 초롱 등불 (v1_A 확정) |
| `20` | `assets/tiles/tile_19_pocheon_cairn.png` | 32x32 | 포천 축석령 소원 돌탑 (v1_A 확정) |
| `21` | `assets/tiles/tile_20_cheorwon_basalt.png` | 32x32 | 철원 한탄강 현무암 절벽 (v1_A 확정) |
| `22` | `assets/tiles/tile_21_cheollyeong_stele.png` | 32x32 | 철령 고개 이항복 시비와 석등 (v1_A 확정) |
| `23` | `assets/tiles/tile_22_hamheung_plaza.png` | 32x32 | 함흥 감영 돌마당과 오방 깃발 (v1_A 확정) |
| `24` | `assets/tiles/tile_23_gapsan_snow_brazier.png` | 32x32 | 갑산 설원 바위와 혹한 화로 (v1_A 확정) |
| `25` | `assets/tiles/tile_24_hyesan_beacon.png` | 32x32 | 혜산진 국경 목책과 봉화대 (v1_A 확정) |
| `210` | `assets/monsters/hanyang_guard.png` | 320x80 | 한양 병조 포졸 단독 스프라이트 (80x80 4프레임 HD-2D) |
| `211` | `assets/monsters/hanyang_podu_captain.png` | 320x80 | 한양 포두 대장 강철수 단독 (80x80 4프레임 HD-2D) |
| `409` | `assets/npcs/npc_hanyang_scholar.png` | 320x80 | 한양 고서점 묵객 노인 (80x80 4프레임 HD-2D) |
| `410` | `assets/npcs/npc_hanyang_official.png` | 320x80 | 한양 병조 동료 무관 윤서진 (80x80 4프레임 HD-2D) |
| `411` | `assets/npcs/npc_pocheon_monk.png` | 320x80 | 포천 도봉산 기인 노승 (80x80 4프레임 HD-2D) |
| `412` | `assets/npcs/npc_pocheon_woodcutter.png` | 320x80 | 포천 누원점 나무꾼 돌쇠 (80x80 4프레임 HD-2D) |
| `413` | `assets/npcs/npc_cheorwon_merchant.png` | 320x80 | 철원 김화 보부상 단주 (80x80 4프레임 HD-2D) |
| `212` | `assets/monsters/hanyang_guard_lantern.png` | 320x80 | 한양 병조 야간 순찰 초롱 포졸 (v1_B 확정, 80x80 4프레임 HD-2D) |
| `213` | `assets/monsters/hanyang_guard_spear.png` | 320x80 | 한양 병조 누비 군복 단창 포졸 (v1_C 확정, 80x80 4프레임 HD-2D) |
| `416` | `assets/npcs/npc_cheollyeong_herbalist.png` | 320x80 | 회양 산약초꾼 의녀 (80x80 4프레임 HD-2D) |
| `415` | `assets/npcs/npc_cheollyeong_sage.png` | 320x80 | 철령 은둔 선비 (80x80 4프레임 HD-2D) |
| `414` | `assets/npcs/npc_cheorwon_ferryman.png` | 320x80 | 철원 한탄강 사공 최영감 (80x80 4프레임 HD-2D) |
| `419` | `assets/npcs/npc_gapsan_exile.png` | 320x80 | 갑산 유배 선비 정약명 (80x80 4프레임 HD-2D) |
| `420` | `assets/npcs/npc_gapsan_hunter.png` | 320x80 | 삼수 설산 곰사냥꾼 (80x80 4프레임 HD-2D) |
| `418` | `assets/npcs/npc_hamheung_envoy.png` | 320x80 | 함흥 감영 늙은 아전 (80x80 4프레임 HD-2D) |
| `417` | `assets/npcs/npc_hamheung_leader.png` | 320x80 | 북청 사자놀음 우두머리 (80x80 4프레임 HD-2D) |
| `708` | `assets/props/prop_cheollyeong_lantern.png` | 64x88 | 철령 이항복 시비·팔괘 석등 - 소등 (64x88 HD-2D) (v1_A) |
| `701` | `assets/props/prop_hanyang_brazier_clue.png` | 64x80 | 한양 옛 서찰 청동 화로·촛대 (64x80 HD-2D) |
| `709` | `assets/props/prop_cheollyeong_lantern_lit.png` | 64x88 | 철령 이항복 시비·팔괘 석등 - 금빛 점화 (64x88 HD-2D) (v1_A) |
| `707` | `assets/props/prop_cheorwon_ferry_post.png` | 64x80 | 철원 한탄강 나루터 계류 말뚝·한지 초롱 (64x80 HD-2D) |
| `705` | `assets/props/prop_cheorwon_kkeokji_rock.png` | 80x64 | 철원 고석정 현무암 꺽지 바위 표식 (80x64 HD-2D) |
| `706` | `assets/props/prop_cheorwon_merchant_cart.png` | 80x64 | 철원 김화 보부상 짐수레·행상 깃발 (80x64 HD-2D) |
| `712` | `assets/props/prop_gapsan_brazier.png` | 64x72 | 갑산 설원 눈 쌓인 무쇠 화로 - 소등 (64x72 HD-2D) |
| `713` | `assets/props/prop_gapsan_brazier_lit.png` | 64x72 | 갑산 설원 활활 타오르는 화로 - 점화 (64x72 HD-2D) |
| `710` | `assets/props/prop_hamheung_drum.png` | 64x80 | 함흥 북청 벽사 큰북 - 평상시 (64x80 HD-2D) |
| `711` | `assets/props/prop_hamheung_drum_lit.png` | 64x80 | 함흥 북청 벽사 큰북 - 공명 파동 활성 (64x80 HD-2D) |
| `702` | `assets/props/prop_hanyang_gate_arch.png` | 96x96 | 한양 흥인지문 야간 샛길 돌문·기와 아치 (96x96 HD-2D) |
| `714` | `assets/props/prop_hyesan_beacon.png` | 64x96 | 혜산진 압록강 석조 봉화대 - 소등 (64x96 HD-2D) |
| `715` | `assets/props/prop_hyesan_beacon_lit.png` | 64x96 | 혜산진 압록강 석조 봉화대 - 불기둥 점화 (64x96 HD-2D) |
| `703` | `assets/props/prop_pocheon_cairn.png` | 64x80 | 포천 축석령 이끼 낀 서낭 돌탑 - 평상시 (64x80 HD-2D) |
| `704` | `assets/props/prop_pocheon_cairn_lit.png` | 64x80 | 포천 축석령 돌탑 - 부적·도깨비불 점화 (64x80 HD-2D) |
| `716` | `assets/props/prop_town_jangseung.png` | 64x96 | 운흥촌 어귀 천하대장군 나무 장승 (64x96 HD-2D) |
| `717` | `assets/props/prop_cheollyeong_lantern_v1_B.png` | 64x88 | 철령 이항복 시비·팔괘 석등 - 소등 (64x88 HD-2D) (v1_B) |
| `718` | `assets/props/prop_cheollyeong_lantern_lit_v1_B.png` | 64x88 | 철령 이항복 시비·팔괘 석등 - 금빛 점화 (64x88 HD-2D) (v1_B) |
| `108` | `assets/characters/player_meditate.png` | 384x768 | 조선 산중 검객 운기조식 가부좌 명상 8방향 4프레임 HD-2D 스프라이트 시트 |
| `109` | `assets/characters/player_meditate_breakthrough.png` | 384x768 | 조선 산중 검객 운기조식 가부좌 10할 돌파 대기 상태 (허공 부양 + 청금 기운 링, 8방향 4프레임 HD-2D) |
| `110` | `assets/characters/player_meditate_geukseong.png` | 384x768 | 조선 산중 검객 운기조식 가부좌 극성 도달 상태 (심청 영기 파동 오라, 8방향 4프레임 HD-2D) |
