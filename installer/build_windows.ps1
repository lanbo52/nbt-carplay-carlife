# Build the one-file Windows installer: installer\dist\NBT-CarPlay-CarLife-Installer-<version>.exe
# The name says what the package does (CarPlay and CarLife; Android Auto is switched off by the package) and the version
# is the payload's (installer\payload\manifest.json), so the file name says which release it is.
# Needs: python installer\make_payload.py run first (installer\payload\manifest.json), a venv with pyinstaller + paramiko:
#   python -m venv build\installer-venv; build\installer-venv\Scripts\python -m pip install pyinstaller "paramiko>=3.4,<4"
param([string]$Python = "$PSScriptRoot\..\build\installer-venv\Scripts\python.exe")
$ErrorActionPreference = 'Stop'
if (-not (Test-Path "$PSScriptRoot\payload\manifest.json")) { throw 'payload missing: run python installer\make_payload.py' }
# --name carries the version, so the exe, the spec and the work folder are all that release
$version = (Get-Content -LiteralPath "$PSScriptRoot\payload\manifest.json" -Raw | ConvertFrom-Json).version
if (-not $version) { throw 'payload manifest has no version' }
$name = "NBT-CarPlay-CarLife-Installer-$version"
Push-Location $PSScriptRoot
try {
    & $Python -m PyInstaller --noconfirm --onefile --windowed --name $name `
        --icon "$PSScriptRoot\ui_assets\car.ico" `
        --add-data "$PSScriptRoot\payload;payload" --add-data "$PSScriptRoot\ui_assets;ui_assets" `
        --distpath dist --workpath build --specpath build "$PSScriptRoot\nbt_aa_installer.py"
    if ($LASTEXITCODE -ne 0) { throw 'PyInstaller failed' }
    Get-Item "dist\$name.exe" | Select-Object Name, Length
} finally { Pop-Location }
