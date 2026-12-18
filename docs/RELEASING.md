# Cómo subir cambios y publicar una release / How to push changes and publish a release

## Español

**Lo fácil: doble clic en `publish.bat`** (en la raíz del proyecto).
1. Te pide un mensaje del cambio.
2. Te pide una versión nueva (por ejemplo `1.0.1`). Si la dejas vacía, solo sube los cambios.
3. Si pones versión: actualiza el número de versión en el código y en el instalador, sube a GitHub y crea la etiqueta `v1.0.1`.
4. GitHub Actions compila todo en sus servidores (hosts de 64 y 32 bits, VST3, standalone, instalador) y publica la release con
   `32to64_Setup.exe` y `32to64_Portable.zip`. Tarda unos 10–20 minutos (pestaña **Actions** del repositorio).
5. Los enlaces de `DOWNLOADS.md` ya apuntan a la nueva versión. No tienes que tocar tu web.

**La primera vez** necesitas: Git, GitHub CLI (`gh auth login` una sola vez). El script crea el repositorio **público** `dskmusic/32to64-by-DSK` (así funcionan Actions, las releases y las descargas desde tu web). Revisa antes que no haya nada privado en el código.

**Compilar en tu PC** (sin GitHub): requisitos Visual Studio 2022 (C++), CMake e Inno Setup 6. Clona JUCE 9.0.7 en `external/JUCE`
(`git clone --depth 1 --branch 9.0.7 https://github.com/juce-framework/JUCE.git external/JUCE`) y ejecuta `./build.ps1`. Resultado en `dist/`.

**A mano**: `git add -A && git commit -m "mensaje" && git push`, y para una release `git tag v1.0.1 && git push origin v1.0.1`.

## English

**Easy way: double-click `publish.bat`** (project root).
1. It asks for a commit message.
2. It asks for a new version (e.g. `1.0.1`). Leave empty to only push changes.
3. With a version: bumps the version number in the code and the installer, pushes to GitHub and creates tag `v1.0.1`.
4. GitHub Actions builds everything on its servers (64/32-bit hosts, VST3, standalone, installer) and publishes a release with
   `32to64_Setup.exe` and `32to64_Portable.zip` (about 10–20 minutes, see the repo's **Actions** tab).
5. The links in `DOWNLOADS.md` already point to the new version; your website needs no change.

**First time** you need Git and GitHub CLI (`gh auth login`, once). The script creates the **public** repo `dskmusic/32to64-by-DSK` (so Actions, releases and website downloads work). Check first that nothing private is in the code.

**Local build** (no GitHub): Visual Studio 2022 (C++), CMake and Inno Setup 6. Clone JUCE 9.0.7 into `external/JUCE`, then run `./build.ps1`. Output in `dist/`.
