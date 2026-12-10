@echo off
chcp 65001 >nul
setlocal
set "PYTHONIOENCODING=utf-8"
cd /d "%~dp0"

echo ====================================================================
echo  [장백비록] GameAudioForge 음원 제작 요청 정리 및 발송 (gaf_batch_v1)
echo ====================================================================
echo.

echo [1/4] 계약 컨텍스트 최신화 (contracts\audio\audio_context.json)...
python tools\designer_tool.py audio export-contract
if errorlevel 1 (
    echo [ERROR] 계약 컨텍스트 갱신에 실패했습니다.
    goto :done
)
echo.

echo [2/4] 브릿지 경로 확인 (.audio_bridge.json)...
python tools\designer_tool.py audio bridge-show --json
echo.

echo [3/4] 발송 대기(pending) 요청 목록 확인...
python tools\designer_tool.py audio req-list --status pending
echo.

echo [4/4] GameAudioForge 수신 폴더로 gaf_batch_v1 내보내기 (pending -^> sent)...
if "%~1"=="--no-pause" (
    python tools\designer_tool.py audio req-export-gaf --mark-sent
) else if "%~1"=="" (
    python tools\designer_tool.py audio req-export-gaf --mark-sent
) else (
    python tools\designer_tool.py audio req-export-gaf --mark-sent %*
)
if errorlevel 1 (
    echo.
    echo [안내] pending 상태의 요청이 없거나 수신 폴더가 지정되지 않았습니다.
    echo        - 기획자 툴 탭 11 서브탭 3에서 새 요청을 추가하거나 상태를 pending으로 변경하세요.
    echo        - sent 상태 요청을 재발송하려면: audio_send_requests.bat --status sent
    goto :done
)

echo.
echo [완료] GameAudioForge 요청서(gaf_batch_v1) 발송이 완료되었습니다!

:done
echo.
if not "%~1"=="--no-pause" pause
endlocal
