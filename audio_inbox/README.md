# Audio Handoff Inbox (`audio_inbox/`)

이 폴더는 외부 음원 생성 프로젝트(**GameAudioForge**)가 생성한 결과물(`jangbaek_audio_v1` 또는 `export_tracks.json`)을 내보내는 **수신함(Inbox)**입니다.  
로컬 전용 작업 공간(`.gitignore` 제외, 이 `README.md`만 Git 추적)이므로 미검증 음원이 게임 빌드나 Git 이력에 섞이지 않습니다.

## 사용 흐름

1. **GameAudioForge에서 내보내기 타깃 폴더 지정**:
   - `<장백비록 루트>/audio_inbox/` (또는 회차별 `<장백비록 루트>/audio_inbox/batch_01/`)로 내보냅니다.
   - 예상 구조 (`jangbaek_audio_v1`):
     ```text
     audio_inbox/batch_01/
     ├── data/
     │   └── audio.json              # schema_version: "jangbaek_audio_v1"
     └── assets/audio/
         ├── bgm/*.ogg
         └── sfx/*.wav
     ```
2. **수신함 확인 및 사전 검증 (Dry-Run)**:
   ```powershell
   python tools/designer_tool.py audio inbox-list --json
   python tools/designer_tool.py audio inbox-import --dry-run --json
   ```
3. **일괄 반입 (`assets/music/**` 복사 + `data/audio.json` 병합 + 요구사항 완료 처리 + `_imported/` 보관)**:
   ```powershell
   python tools/designer_tool.py audio inbox-import --json
   ```
