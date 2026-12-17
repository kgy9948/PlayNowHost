@echo off
setlocal enabledelayedexpansion

set SERVICE_NAME=PlayNowHostService
set "SERVICE_CONFIG_DIR=%ProgramData%\NAMU.LABS\PlayNow Host"
set "SERVICE_CONFIG_FILE=%SERVICE_CONFIG_DIR%\service_start_type.txt"

rem Remember the start type for the next install (upgrade)
sc qc %SERVICE_NAME% >nul 2>&1
if %ERRORLEVEL%==0 (
    if not exist "%SERVICE_CONFIG_DIR%\" mkdir "%SERVICE_CONFIG_DIR%\"
    for /f "tokens=3" %%i in ('sc qc %SERVICE_NAME% ^| findstr /C:"START_TYPE"') do set "CURRENT_START_TYPE=%%i"
    if "!CURRENT_START_TYPE!"=="2" (
        sc qc %SERVICE_NAME% | findstr /C:"(DELAYED)" >nul
        if !ERRORLEVEL!==0 (set "CONTENT=2-delayed") else (set "CONTENT=2")
    ) else if "!CURRENT_START_TYPE!" NEQ "" (
        set "CONTENT=!CURRENT_START_TYPE!"
    ) else (
        set "CONTENT=unknown"
    )
    echo !CONTENT!> "%SERVICE_CONFIG_FILE%"
)

schtasks /delete /f /tn "PlayNow Host\Start at logon" >nul 2>&1
schtasks /delete /f /tn "PlayNow Host\Start at boot" >nul 2>&1

net stop %SERVICE_NAME%
sc delete %SERVICE_NAME%
