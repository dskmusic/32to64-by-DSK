@echo off
rem ============================================================================
rem  32to64 by DSK - subir cambios a GitHub y (opcional) lanzar una nueva release.
rem  Doble clic. La primera vez crea el repositorio PUBLICO en GitHub (necesita 'gh auth login').
rem  Upload changes to GitHub and (optionally) publish a new release.
rem ============================================================================
setlocal
cd /d "%~dp0"
set "REPO=dskmusic/32to64-by-DSK"

where git >nul 2>nul || (echo [ERROR] Instala Git / Install Git: https://git-scm.com & pause & exit /b 1)

if not exist ".git" (
  git init -b main || goto :fail
)
git remote get-url origin >nul 2>nul
if errorlevel 1 (
  where gh >nul 2>nul || (echo [ERROR] Instala GitHub CLI: https://cli.github.com y ejecuta: gh auth login & pause & exit /b 1)
  echo Creando repositorio PUBLICO %REPO% ...
  git add -A && git commit -m "Initial commit" || goto :fail
  gh repo create %REPO% --public --source . --remote origin --push || goto :fail
)

echo.
set /p MSG=Mensaje del cambio / Commit message (Enter = "Update"): 
if "%MSG%"=="" set "MSG=Update"

set /p VER=Version nueva, ej. 1.0.1 (vacio = solo subir, sin release) / New version (empty = push only): 
if not "%VER%"=="" (
  powershell -NoProfile -Command "(gc Source/Config.h) -replace 'kVersion = \"[^\"]*\"','kVersion = \"%VER%\"' | Set-Content Source/Config.h -Encoding utf8; (gc installer/32to64.iss) -replace '#define AppVer  \"[^\"]*\"','#define AppVer  \"%VER%\"' | Set-Content installer/32to64.iss -Encoding utf8"
)

git add -A
git commit -m "%MSG%"
git push -u origin main || goto :fail

if not "%VER%"=="" (
  git tag -f v%VER% || goto :fail
  git push -f origin v%VER% || goto :fail
  echo.
  echo Listo. GitHub compila y publica la release v%VER% en unos minutos:
  echo https://github.com/%REPO%/actions
  echo https://github.com/%REPO%/releases
) else (
  echo.
  echo Cambios subidos / Changes pushed.
)
pause
exit /b 0

:fail
echo.
echo [ERROR] Algo fallo / Something failed. Revisa el mensaje de arriba / See the message above.
pause
exit /b 1
