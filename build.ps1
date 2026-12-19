# Compila todo y genera dist\ (VST3 instrumento, VST3 FX, standalone, hosts 64/32) + instalador.
# Los hosts se compilan primero y se incrustan en el VST3 y el standalone (archivo único / portable).
$ErrorActionPreference = 'Stop'
$cm = (Get-Command cmake -ErrorAction SilentlyContinue).Source
if (-not $cm) { $cm = 'D:\Microsoft Visual Studio\cmake\bin\cmake.exe' }
$iscc = "$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe"
if (-not (Test-Path $iscc)) { $iscc = "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe" }
function Run($exe, $argList) { & $exe @argList; if ($LASTEXITCODE -ne 0) { throw "falló: $exe $argList" } }

Run $cm @('-S','.','-B','build64','-G','Visual Studio 17 2022','-A','x64')
Run $cm @('-S','.','-B','build32','-G','Visual Studio 17 2022','-A','Win32')
Run $cm @('--build','build64','--config','Release','--target','S2T_Host','--parallel')
Run $cm @('--build','build32','--config','Release','--target','S2T_Host','--parallel')

New-Item -ItemType Directory -Force Resources\hosts, dist | Out-Null
Copy-Item build64\S2T_Host_artefacts\Release\32to64Host64.exe Resources\hosts\ -Force
Copy-Item build32\S2T_Host_artefacts\Release\32to64Host32.exe Resources\hosts\ -Force

Run $cm @('-S','.','-B','build64')   # ahora detecta Resources\hosts y los incrusta
Run $cm @('--build','build64','--config','Release','--parallel')

Remove-Item -Recurse -Force dist\32to64.vst3, 'dist\32to64 FX.vst3' -ErrorAction SilentlyContinue
Copy-Item -Recurse build64\S2T_artefacts\Release\VST3\32to64.vst3 dist\
Copy-Item -Recurse 'build64\S2T_FX_artefacts\Release\VST3\32to64 FX.vst3' dist\
Copy-Item build64\S2T_artefacts\Release\Standalone\32to64.exe "dist\32to64 Standalone.exe" -Force
Copy-Item Resources\hosts\32to64Host64.exe, Resources\hosts\32to64Host32.exe dist\ -Force
if (Test-Path $iscc) { Run $iscc @('installer\32to64.iss') } else { Write-Warning 'Inno Setup no encontrado: sin instalador.' }
