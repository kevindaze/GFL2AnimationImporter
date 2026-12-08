param(
    [switch]$Test,
    [switch]$CI,
    [string]$OutputDirectory = 'G:\Project\GFL2-mod\artifact\gfl2-animation-importer'
)
$ErrorActionPreference = 'Stop'
Set-Location -LiteralPath $PSScriptRoot

$version = (Get-Content -LiteralPath (Join-Path $PSScriptRoot 'version.txt') -Raw).Trim()
if ($version -notmatch '^\d+\.\d+\.\d+$') { throw "version.txt 格式錯誤：$version（須為 X.Y.Z）" }

$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
$vsRoot = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (!$vsRoot) { throw '需要 Visual Studio C++ x64 工具。' }
$devCmd = Join-Path $vsRoot 'Common7\Tools\VsDevCmd.bat'
$devEnv = & cmd.exe /c "`"$devCmd`" -no_logo -arch=x64 -host_arch=x64 >nul && set"
foreach ($line in $devEnv) {
    if ($line -match '^([^=]+)=(.*)$') { [Environment]::SetEnvironmentVariable($matches[1], $matches[2], 'Process') }
}

New-Item -ItemType Directory -Force build, $OutputDirectory | Out-Null

# Generate version header (avoids PowerShell 5.1 vs pwsh 7 quote-escaping differences on /D macros)
Set-Content -LiteralPath 'build\version_info.h' -Encoding UTF8 -Value @(
    '#pragma once'
    "#define GFL2_VERSION `"$version`""
    "#define GFL2_VERSION_W L`"$version`""
)

# 1. MinHook C sources
$cfiles = @(
    'native\third_party\minhook\src\buffer.c',
    'native\third_party\minhook\src\hook.c',
    'native\third_party\minhook\src\trampoline.c',
    'native\third_party\minhook\src\hde\hde64.c'
)
& cl.exe /nologo /c /O2 /MT /W3 /TC '/Fo:build\' $cfiles
if ($LASTEXITCODE) { throw 'MinHook 編譯失敗' }

# 2. Runtime DLL (IL2CPP runtime + Win32 in-game overlay panel)
& cl.exe /nologo /c /O2 /MT /W4 /EHsc /std:c++20 /utf-8 /I native /I native\third_party /Fo:build\overlay_panel.obj native\overlay_panel.cpp
if ($LASTEXITCODE) { throw '遊戲內面板編譯失敗' }
& cl.exe /nologo /c /O2 /MT /W4 /EHsc /std:c++20 /utf-8 /I build /FIversion_info.h /I native /I native\third_party /Fo:build\runtime.obj native\runtime.cpp
if ($LASTEXITCODE) { throw '模組編譯失敗' }
& link.exe /nologo /DLL "/OUT:$OutputDirectory\GFL2.LoungePose.dll" build\runtime.obj build\overlay_panel.obj build\buffer.obj build\hook.obj build\trampoline.obj build\hde64.obj kernel32.lib user32.lib gdi32.lib comdlg32.lib dbghelp.lib xaudio2.lib
if ($LASTEXITCODE) { throw '模組連結失敗' }

# 3. Native VMD/FBX Animation Importer helper executable
& cl.exe /nologo /c /O2 /MT /W2 /TC /I native\third_party /Fo:build\ufbx.obj native\third_party\ufbx\ufbx.c
if ($LASTEXITCODE) { throw 'ufbx 編譯失敗' }
& cl.exe /nologo /c /O2 /MT /W3 /EHsc /std:c++20 /utf-8 /I native /I native\third_party /I native\import /Fo:build\animation_import_main.obj native\animation_import_main.cpp
if ($LASTEXITCODE) { throw 'VMD/FBX 轉換器編譯失敗' }
& link.exe /nologo "/OUT:$OutputDirectory\GFL2.AnimationImport.exe" build\animation_import_main.obj build\ufbx.obj normaliz.lib kernel32.lib
if ($LASTEXITCODE) { throw 'VMD/FBX 轉換器連結失敗' }

# 4. Native Standalone Win32 Launcher (zero .NET dependency!)
& cl.exe /nologo /c /O2 /MT /W4 /EHsc /std:c++20 /utf-8 /I build /FIversion_info.h /Fo:build\launcher.obj native\launcher.cpp
if ($LASTEXITCODE) { throw '啟動器編譯失敗' }
& link.exe /nologo /SUBSYSTEM:WINDOWS "/OUT:$OutputDirectory\GFL2.Launcher.exe" build\launcher.obj kernel32.lib user32.lib gdi32.lib comdlg32.lib shell32.lib advapi32.lib bcrypt.lib psapi.lib
if ($LASTEXITCODE) { throw '啟動器連結失敗' }

# Remove obsolete .NET launcher files if upgrading an existing folder
foreach ($old in @('GFL2.Launcher.dll', 'GFL2.Launcher.deps.json', 'GFL2.Launcher.runtimeconfig.json', 'GFL2.Launcher.pdb', 'GFL2.Pose.Managed.dll')) {
    Remove-Item -Force -ErrorAction SilentlyContinue (Join-Path $OutputDirectory $old)
}

Copy-Item -Force -LiteralPath native\third_party\minhook\LICENSE.txt -Destination (Join-Path $OutputDirectory 'LICENSE.MinHook.txt')
Copy-Item -Force -LiteralPath native\third_party\nlohmann\LICENSE.MIT -Destination (Join-Path $OutputDirectory 'LICENSE.nlohmann.txt')
Copy-Item -Force -LiteralPath native\third_party\ufbx\LICENSE -Destination (Join-Path $OutputDirectory 'LICENSE.ufbx.txt')
Copy-Item -Force -LiteralPath version.txt -Destination (Join-Path $OutputDirectory 'version.txt')
Copy-Item -Force -LiteralPath README.md -Destination (Join-Path $OutputDirectory 'README.md')
Copy-Item -Force -LiteralPath README.ja.md -Destination (Join-Path $OutputDirectory 'README.ja.md')

# 5. Bundle DollMI 3DMigoto host runtime directly alongside GFL2.Launcher.exe and Mods\
# (3DMigoto/XXMI rejects parent traversal like ..\..\Mods, so d3d11.dll & d3dx.ini MUST sit beside Mods\)
New-Item -ItemType Directory -Force (Join-Path $OutputDirectory 'Mods') | Out-Null
Copy-Item -Force -Path 'native\third_party\dollmi\*' -Destination $OutputDirectory
Remove-Item -Recurse -Force -ErrorAction SilentlyContinue (Join-Path $OutputDirectory 'runtime\dollmi')

# 6. Bundle Ryu MMD master model into release output (both local and CI builds)
$bundledRyu = Join-Path $PSScriptRoot 'models\ryu'
if (Test-Path -LiteralPath $bundledRyu) {
    $ryuOut = Join-Path $OutputDirectory 'models\ryu'
    New-Item -ItemType Directory -Force $ryuOut | Out-Null
    Copy-Item -Force -LiteralPath (Get-ChildItem -LiteralPath $bundledRyu -File | ForEach-Object { $_.FullName }) -Destination $ryuOut
}

# 7. Bundle interaction audio WAV assets into release output
$bundledAudio = Join-Path $PSScriptRoot 'audio'
if (Test-Path -LiteralPath $bundledAudio) {
    $audioOut = Join-Path $OutputDirectory 'audio'
    New-Item -ItemType Directory -Force $audioOut | Out-Null
    Copy-Item -Force -Recurse -Path (Join-Path $bundledAudio '*') -Destination $audioOut
}

if ($Test) {
    & cl.exe /nologo /O2 /MT /EHsc /W4 /std:c++20 /utf-8 /Fo:build\pose_tests.obj /Fe:build\pose_tests.exe tests\pose_tests.cpp
    if ($LASTEXITCODE) { throw '姿勢測試編譯失敗' }
    & .\build\pose_tests.exe
    if ($LASTEXITCODE) { throw '姿勢數學測試失敗' }

    & cl.exe /nologo /O2 /MT /EHsc /W4 /std:c++20 /utf-8 /I native /I native\third_party /Fo:build\gfl2_feature_tests.obj /Fe:build\gfl2_feature_tests.exe tests\gfl2_feature_tests.cpp build\buffer.obj build\hook.obj build\trampoline.obj build\hde64.obj /link kernel32.lib user32.lib xaudio2.lib
    if ($LASTEXITCODE) { throw '功能測試編譯失敗' }
    & .\build\gfl2_feature_tests.exe
    if ($LASTEXITCODE) { throw '功能測試失敗' }

    $selfTestArgs = if ($CI) { @('--self-test', '--ci') } else { @('--self-test') }
    $process = Start-Process -FilePath (Join-Path $OutputDirectory 'GFL2.Launcher.exe') -ArgumentList $selfTestArgs -PassThru -Wait -WindowStyle Hidden
    Get-Content -LiteralPath (Join-Path $OutputDirectory 'self-test.txt')
    if ($process.ExitCode) { throw '啟動器自我檢查失敗' }
}

Write-Host "Built v${version} (native standalone): $OutputDirectory\GFL2.Launcher.exe"
