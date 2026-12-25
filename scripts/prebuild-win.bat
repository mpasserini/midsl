@echo off
REM - CALL "$(SolutionDir)scripts\prebuild-win.bat" "$(TargetExt)" "$(BINARY_NAME)" "$(Platform)" "$(TargetPath)" "$(OutDir)"
REM set FORMAT=%1
REM set NAME=%2
REM set PLATFORM=%3
REM set BUILT_BINARY=%4

set "WEB_SOURCE=%~dp0..\resources\web"
set "WEB_DEST=%~5web"
if exist "%WEB_SOURCE%" (
  xcopy /E /I /Y "%WEB_SOURCE%" "%WEB_DEST%" >nul
  if errorlevel 1 exit /b 1
)
