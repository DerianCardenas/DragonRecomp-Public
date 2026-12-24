@echo off
setlocal enabledelayedexpansion

REM ============================================================
REM   DragonRecomp Studio - Lanzador para Windows
REM   Compila (si hace falta) y abre la interfaz grafica.
REM   Haz doble clic en este archivo para iniciar.
REM ============================================================

set "REPO_ROOT=%~dp0"
cd /d "%REPO_ROOT%"

set "STUDIO_EXE=%REPO_ROOT%build\studio\dragon-studio.exe"
set "STUDIO_EXE_CFG=%REPO_ROOT%build\studio\Release\dragon-studio.exe"

REM --- Auto-detectar toolchain y dependencias locales en Windows ---
REM   DRAGON_TOOLCHAIN_DIR: carpeta de un MinGW/LLVM propio (raiz o su 'bin').
REM   DRAGON_SDL3_DIR: prefijo de SDL3 (raiz, 'bin' o x86_64-w64-mingw32\bin).
REM   Sin esas variables se buscan instalaciones genericas bajo %USERPROFILE%\tools
REM   y, si no hay ninguna, se usa lo que ya este en el PATH.
if defined DRAGON_TOOLCHAIN_DIR (
    if exist "%DRAGON_TOOLCHAIN_DIR%\bin" (
        set "PATH=%DRAGON_TOOLCHAIN_DIR%\bin;!PATH!"
    ) else if exist "%DRAGON_TOOLCHAIN_DIR%" (
        set "PATH=%DRAGON_TOOLCHAIN_DIR%;!PATH!"
    )
)
if defined DRAGON_SDL3_DIR (
    if exist "%DRAGON_SDL3_DIR%\x86_64-w64-mingw32\bin" (
        set "PATH=%DRAGON_SDL3_DIR%\x86_64-w64-mingw32\bin;!PATH!"
    ) else if exist "%DRAGON_SDL3_DIR%\bin" (
        set "PATH=%DRAGON_SDL3_DIR%\bin;!PATH!"
    ) else if exist "%DRAGON_SDL3_DIR%" (
        set "PATH=%DRAGON_SDL3_DIR%;!PATH!"
    )
)
if exist "%USERPROFILE%\tools\w64devkit\bin" (
    set "PATH=%USERPROFILE%\tools\w64devkit\bin;!PATH!"
)
REM   Cualquier SDL3* instalado bajo %USERPROFILE%\tools, sin fijar la version.
for /d %%D in ("%USERPROFILE%\tools\SDL3*") do (
    if exist "%%~fD\x86_64-w64-mingw32\bin" (
        set "PATH=%%~fD\x86_64-w64-mingw32\bin;!PATH!"
    ) else if exist "%%~fD\bin" (
        set "PATH=%%~fD\bin;!PATH!"
    )
)

REM --- Si ya esta compilado, lanzarlo directamente ---
if exist "%STUDIO_EXE%" (
    start "" "%STUDIO_EXE%" %*
    goto :eof
)
if exist "%STUDIO_EXE_CFG%" (
    start "" "%STUDIO_EXE_CFG%" %*
    goto :eof
)

echo ========================================================
echo   DragonRecomp Studio no esta compilado todavia.
echo   Compilando por primera vez (esto puede tardar)...
echo ========================================================
echo.

where cmake >nul 2>nul
if %errorlevel% neq 0 (
    echo Error: CMake no esta instalado o no esta en el PATH.
    echo Descargalo desde https://cmake.org/download/
    echo.
    pause
    exit /b 1
)

REM --- Configurar ---
if not exist "%REPO_ROOT%build" mkdir "%REPO_ROOT%build"
cmake -S "%REPO_ROOT%." -B "%REPO_ROOT%build" -DCMAKE_BUILD_TYPE=Release
if %errorlevel% neq 0 (
    echo.
    echo Error en la configuracion de CMake.
    echo Si falla por SDL3, instalalo con vcpkg:
    echo     vcpkg install sdl3
    echo y vuelve a ejecutar con:
    echo     -DCMAKE_TOOLCHAIN_FILE=C:\ruta\a\vcpkg\scripts\buildsystems\vcpkg.cmake
    echo.
    pause
    exit /b 1
)

REM --- Compilar Studio y los 10 recompiladores (las 10 consolas) ---
cmake --build "%REPO_ROOT%build" --config Release --target dragon-studio ^
    nesrecomp snesrecomp gbrecomp gbarecomp smsrecomp pcerecomp mdrecomp ^
    ndsrecomp psprecomp psxrecomp
if %errorlevel% neq 0 (
    echo.
    echo Error durante la compilacion.
    echo.
    pause
    exit /b 1
)

echo.
echo ========================================================
echo   Compilacion exitosa. Iniciando DragonRecomp Studio...
echo ========================================================

if exist "%STUDIO_EXE%" (
    start "" "%STUDIO_EXE%" %*
) else if exist "%STUDIO_EXE_CFG%" (
    start "" "%STUDIO_EXE_CFG%" %*
) else (
    echo No se encontro el ejecutable tras compilar. Revisa la salida anterior.
    pause
    exit /b 1
)

endlocal
