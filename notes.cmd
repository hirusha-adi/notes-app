@echo off
setlocal DisableDelayedExpansion
"%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe" -NoLogo -NoProfile -ExecutionPolicy RemoteSigned -File "%~dp0packaging\notes.ps1" %*
if not "%errorlevel%"=="0" exit /b %errorlevel%
if /i not "%~1"=="install" exit /b 0

rem New shells get the registry update. Also refresh this Command Prompt.
set "bin=%LOCALAPPDATA%\Programs\Vesper\bin"
for %%I in (notes-app.exe) do if /i "%%~$PATH:I"=="%bin%\notes-app.exe" exit /b 0
endlocal & set "PATH=%bin%;%PATH%"
exit /b 0
