@echo off
echo ========================================
echo Building version.dll (Static Release)
echo ========================================

set MSBUILD="C:\Program Files\Microsoft Visual Studio\2022\Community\MSBuild\Current\Bin\MSBuild.exe"
set PROJECT="C:\customGit\version\version.vcxproj"

%MSBUILD% %PROJECT% /p:Configuration=Release /p:Platform=Win32 /v:normal /m

if %ERRORLEVEL% EQU 0 (
    echo.
    echo ========================================
    echo Build SUCCESSFUL!
    echo ========================================
    echo Output: C:\customGit\version\bin\Release\version.dll
) else (
    echo.
    echo ========================================
    echo Build FAILED! Error code: %ERRORLEVEL%
    echo ========================================
)

pause
