@echo off
setlocal enabledelayedexpansion

rem PlayNow Host service installer
rem  - starts at boot (auto), before anyone signs in; the service waits for the console session
rem  - Windows restarts the service if it crashes (3 s, 5 s, 10 s, then every 30 s; counter resets daily)
rem  - a logon/boot scheduled task starts it again if it was stopped by mistake
rem  - stops older Sunshine/Apollo services that would fight over the same ports (start type kept as manual)

for %%I in ("%~dp0\..") do set "ROOT_DIR=%%~fI"

set SERVICE_NAME=PlayNowHostService
set "SERVICE_BIN=%ROOT_DIR%\tools\sunshinesvc.exe"
set "SERVICE_CONFIG_DIR=%ProgramData%\NAMU.LABS\PlayNow Host"
set "SERVICE_CONFIG_FILE=%SERVICE_CONFIG_DIR%\service_start_type.txt"

rem Default: start at boot. The user can still switch to manual in PlayNow Host settings.
set SERVICE_START_TYPE=auto

rem Older hosts on the same ports: stop them and switch them to manual start
for %%S in (ApolloService SunshineService sunshinesvc) do (
    sc qc %%S >nul 2>&1
    if !ERRORLEVEL!==0 (
        echo Stopping conflicting service %%S
        net stop %%S >nul 2>&1
        sc config %%S start= demand >nul 2>&1
    )
)

sc qc %SERVICE_NAME% > nul 2>&1
if %ERRORLEVEL%==0 (
    net stop %SERVICE_NAME%
    set SC_CMD=config
) else (
    set SC_CMD=create
)

rem Keep the start type chosen before an upgrade
if exist "%SERVICE_CONFIG_FILE%" (
    for /f "usebackq delims=" %%a in ("%SERVICE_CONFIG_FILE%") do set "SAVED_START_TYPE=%%a"
    if "!SAVED_START_TYPE!"=="2-delayed" set SERVICE_START_TYPE=delayed-auto
    if "!SAVED_START_TYPE!"=="2" set SERVICE_START_TYPE=auto
    if "!SAVED_START_TYPE!"=="3" set SERVICE_START_TYPE=demand
    if "!SAVED_START_TYPE!"=="4" set SERVICE_START_TYPE=disabled
    del "%SERVICE_CONFIG_FILE%"
)

echo Service start type: [!SERVICE_START_TYPE!]
sc %SC_CMD% %SERVICE_NAME% binPath= "\"%SERVICE_BIN%\"" start= %SERVICE_START_TYPE% DisplayName= "PlayNow Host"
sc description %SERVICE_NAME% "PlayNow Host streams this PC to PlayNow Android and Moonlight/Artemis clients."

rem Recovery: restart on any failure, including a non-zero exit
sc failure %SERVICE_NAME% reset= 86400 actions= restart/3000/restart/5000/restart/10000
sc failureflag %SERVICE_NAME% 1

rem Watchdog: at boot and at every sign-in make sure the service is running
schtasks /create /f /tn "PlayNow Host\Start at logon" /sc onlogon /ru SYSTEM /rl highest /tr "sc.exe start %SERVICE_NAME%" >nul
schtasks /create /f /tn "PlayNow Host\Start at boot" /sc onstart /delay 0001:00 /ru SYSTEM /rl highest /tr "sc.exe start %SERVICE_NAME%" >nul

net start %SERVICE_NAME%
exit /b 0
