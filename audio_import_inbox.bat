@echo off
chcp 65001 >nul
setlocal
set "PYTHONIOENCODING=utf-8"
cd /d "%~dp0"

echo ====================================================================
echo  [장백비록] GameAudioForge 생성 음원 및 JSON 일괄 반입 (audio_inbox)
echo ====================================================================
echo.

echo [1/4] 수신함(audio_inbox\) 대기 배치 확인...
python tools\designer_tool.py audio inbox-list
echo.

echo [2/4] 사전 무결성 검증 (Dry-Run)...
python tools\designer_tool.py audio inbox-import --overwrite --dry-run
if errorlevel 1 (
    echo.
    echo [안내] audio_inbox\에 처리할 대기 배치가 없거나 검증 오류가 발생했습니다.
    echo        GameAudioForge에서 타깃 폴더를 "%~dp0audio_inbox\[배치명]" 으로 내보낸 뒤 다시 실행하세요.
    goto :done
)
echo.

echo [3/4] 정식 반입 실행 (assets\music\ 복사 + data\audio.json 병합 + 요청 완료 + _imported\ 보관)...
python tools\designer_tool.py audio inbox-import --overwrite
if errorlevel 1 (
    echo [ERROR] 오디오 반입 중 오류가 발생했습니다.
    goto :done
)
echo.

echo [4/4] 오디오 및 전체 기획 데이터 무결성 검증...
python tools\designer_tool.py audio verify
python tools\designer_tool.py validate
if errorlevel 1 (
    echo [WARN] 무결성 검증에서 확인이 필요한 항목이 발견되었습니다.
    goto :done
)

echo.
echo [완료] 생성 음원 및 JSON 반입·검증이 모두 완료되었습니다! (인게임 F11로 즉시 청음 가능)

:done
echo.
if not "%~1"=="--no-pause" pause
endlocal
