# Sim 단독 테스트 빌드·실행 — UE도 에디터도 필요 없다.
#
# Sim/은 엔진 비의존 순수 C++이라 MSVC로 바로 컴파일된다. 전투 규칙을 고친 뒤
# 에디터를 닫고 풀 빌드하는 왕복 없이 여기서 먼저 확인한다.
#
#   사용법:  .\RunSimTests.ps1          (빌드 + 실행)
#            .\RunSimTests.ps1 -W4      (경고도 같이 본다 — 죽은 코드를 잡아 준다)
#
# 종료 코드 0 = 전부 통과.

param([switch]$W4)

$ErrorActionPreference = 'Stop'

$TestsDir = $PSScriptRoot
$SimDir   = Split-Path $TestsDir -Parent
$OutDir   = Join-Path $env:TEMP 'FMSimTests'

# ── Visual Studio 찾기 (vswhere가 정석. 없으면 통째로 훑는다) ──
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vcvars  = $null
if (Test-Path $vswhere) {
    $vsRoot = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if ($vsRoot) { $vcvars = Join-Path $vsRoot 'VC\Auxiliary\Build\vcvars64.bat' }
}
if (-not $vcvars -or -not (Test-Path $vcvars)) {
    $vcvars = Get-ChildItem "C:\Program Files*\Microsoft Visual Studio\*\*\VC\Auxiliary\Build\vcvars64.bat" -ErrorAction SilentlyContinue |
              Sort-Object FullName -Descending | Select-Object -First 1 -ExpandProperty FullName
}
if (-not $vcvars) { throw "vcvars64.bat을 못 찾았다 — Visual Studio C++ 도구가 필요하다" }

New-Item -ItemType Directory -Force $OutDir | Out-Null
$exe  = Join-Path $OutDir 'FMSimTests.exe'
$warn = if ($W4) { '/W4' } else { '/W3' }

# /utf-8 필수 — 소스가 한글 주석을 쓴다 (cp949로 읽히면 깨진다, STATUS §5)
# /DFM_SIM_STANDALONE_TEST — 이게 없으면 테스트 파일은 빈 파일이다 (UE 빌드와 공존하기 위한 가드)
$srcs = @(
    (Join-Path $TestsDir 'ContactRulesTest.cpp')
    (Join-Path $SimDir   'CombatSim.cpp')
    (Join-Path $SimDir   'AIBrain.cpp')
    (Join-Path $SimDir   'NavGrid.cpp')
) | ForEach-Object { '"' + $_ + '"' }

$cl = "cl /nologo /std:c++20 /utf-8 $warn /EHsc /permissive- /DFM_SIM_STANDALONE_TEST " +
      "/Fo:`"$OutDir\\`" /Fe:`"$exe`" " + ($srcs -join ' ')

Write-Host "[빌드] $OutDir" -ForegroundColor Cyan
$log = cmd /c "`"$vcvars`" >nul 2>&1 && $cl 2>&1"
$build = $LASTEXITCODE

# cl은 파일명을 한 줄씩 찍는다 — 경고·에러만 남겨 본다
$log | Where-Object { $_ -match 'warning|error' } | ForEach-Object { Write-Host $_ -ForegroundColor Yellow }

if ($build -ne 0) {
    $log | ForEach-Object { Write-Host $_ }
    throw "빌드 실패"
}

Write-Host "[실행]" -ForegroundColor Cyan
& $exe
exit $LASTEXITCODE
