#requires -Version 7
# WebView2 SDK를 third_party/webview2-prep에 설치한다.
# 패키지는 헤더, 정적 로더, 라이선스를 제공한다.
# third_party/webview2-prep.json의 버전과 SHA-256을 검사한다.
# 로더는 CRT 중립이므로 Debug·Release에서 같은 파일을 사용한다.
# 캐시된 nupkg는 -ArchiveDirectory로 지정한다.
# -Offline을 주면 nupkg가 없어도 받으러 가지 않고 실패한다.
# 페이지 실행에 필요한 Evergreen Runtime은 별도로 설치한다
# (docs/concepts/consumer-contract.md).
# 설치 자리는 패키지를 풀어 검사한 뒤에 바꾸며, 비어 있지 않은 폴더는 이 스크립트가 만든
# 설치본일 때만 바꾼다 (fetch_common.ps1).

[CmdletBinding()]
param(
    [string]$Destination,
    [string]$PinFile,
    [string]$ArchiveDirectory,
    [switch]$Force,
    # 네트워크를 쓰지 않는다. 아카이브가 없거나 해시가 다르면 받지 않고
    # 어디에 두어야 하는지만 말하고 실패한다.
    [switch]$Offline
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
# 진행 막대는 Invoke-WebRequest를 몇 배 느리게 만든다.
$ProgressPreference = 'SilentlyContinue'

. (Join-Path $PSScriptRoot 'fetch_common.ps1')

$repository_root = Split-Path -Parent $PSScriptRoot
if (-not $PinFile) {
    $PinFile = Join-Path $repository_root 'third_party\webview2-prep.json'
}
if (-not (Test-Path -LiteralPath $PinFile -PathType Leaf)) {
    throw "The WebView2 SDK pin file was not found: $PinFile"
}
if (-not $Destination) {
    $Destination = Join-Path $repository_root 'third_party\webview2-prep'
}
if (-not $ArchiveDirectory) {
    $ArchiveDirectory = Join-Path $repository_root 'third_party\webview2-prep-archives'
}

$pin = Get-Content -Raw -LiteralPath $PinFile | ConvertFrom-Json

function Get-FileHashText {
    param([string]$path)

    return (Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash.ToLowerInvariant()
}

# 이미 이 판번이 설치되어 있는지 본다.
# 판번과 아카이브 SHA-256이 핀과 같고 설치 목록이 모두 있으면 아무것도 하지 않는다.
function Test-Installed {
    $installed = Read-InstallManifest -destination $Destination
    if ($null -eq $installed -or
        (Get-ManifestValue -manifest $installed -path 'version') -ne $pin.version -or
        (Get-ManifestValue -manifest $installed -path 'sha256') -ne $pin.asset.sha256) {
        return $false
    }
    foreach ($name in $pin.install.PSObject.Properties.Name) {
        $target = Join-Path $Destination $pin.install.$name
        if (-not (Test-Path -LiteralPath $target -PathType Leaf)) {
            return $false
        }
    }
    return $true
}

if ((Test-Installed) -and -not $Force) {
    Write-Output "Already installed: $Destination"
    Write-Output "  WebView2 SDK   : $($pin.version)"
    Write-Output 'Give -Force to install it again.'
    return
}

# 받기 전에 본다. 바꿀 수 없는 자리를 받은 뒤에 알리지 않는다.
# source까지 맞대는 것은 다른 스크립트의 설치본을 덮지 않기 위해서다.
Assert-InstallDestination -destination $Destination -is_installation {
    param($manifest)

    $null -ne (Get-ManifestValue -manifest $manifest -path 'version') -and
    $null -ne (Get-ManifestValue -manifest $manifest -path 'sha256') -and
    (Get-ManifestValue -manifest $manifest -path 'source') -eq $pin.source
}

# nupkg를 확보한다.
# 이미 받아 둔 것이 해시까지 맞으면 다시 받지 않는다.
#  - 진행 메시지는 Write-Host로 낸다. Write-Output으로 내면 반환 스트림에 섞여
#    호출자가 경로 대신 메시지까지 받는다.
function Resolve-Asset {
    $asset = $pin.asset
    New-Item -ItemType Directory -Force -Path $ArchiveDirectory | Out-Null
    $path = Join-Path $ArchiveDirectory $asset.file

    if (Test-Path -LiteralPath $path -PathType Leaf) {
        if ((Get-FileHashText -path $path) -eq $asset.sha256.ToLowerInvariant()) {
            Write-Host "cached         : $($asset.file)"
            return $path
        }
        if ($Offline) {
            throw @"
The WebView2 SDK package does not match the pinned hash, and -Offline forbids fetching it:
  $path
  expected: $($asset.sha256)
  actual  : $((Get-FileHashText -path $path))
Replace it with the pinned archive and run again.
"@
        }
        Write-Host "stale, refetch : $($asset.file)"
        Remove-Item -LiteralPath $path -Force
    }

    if ($Offline) {
        throw @"
The WebView2 SDK package was not found, and -Offline forbids fetching it:
  $path
Put the archive there (or pass -ArchiveDirectory) and run again.
"@
    }
    if (-not $pin.asset_base_url) {
        throw @"
The WebView2 SDK package was not found and the pin file has no asset_base_url:
  $path
Download it by hand and put it there, or pass -ArchiveDirectory.
"@
    }
    $url = '{0}/{1}' -f $pin.asset_base_url.TrimEnd('/'), $asset.file
    Write-Host "downloading    : $url"
    try {
        Invoke-WebRequest -Uri $url -OutFile $path -UseBasicParsing
    }
    catch {
        throw @"
Failed to download the WebView2 SDK package: $url
$($_.Exception.Message)

Fetch it with a browser and put it in: $ArchiveDirectory
"@
    }

    $actual = Get-FileHashText -path $path
    if ($actual -ne $asset.sha256.ToLowerInvariant()) {
        Remove-Item -LiteralPath $path -Force
        throw @"
The WebView2 SDK package does not match the pinned hash, so it was discarded.
  expected: $($asset.sha256)
  actual  : $actual
  url     : $url
"@
    }
    return $path
}

Write-Output "Pin file       : $PinFile"
Write-Output "WebView2 SDK   : $($pin.version)"
Write-Output "Destination    : $Destination"

$archive = Resolve-Asset

$staging = Join-Path $repository_root 'build\webview2-prep-staging'
if (Test-Path -LiteralPath $staging) {
    Remove-Item -LiteralPath $staging -Recurse -Force
}
New-Item -ItemType Directory -Force -Path $staging | Out-Null

try {
    # nupkg는 zip이다. 확장자를 바꾸지 않아도 -LiteralPath로 그대로 풀린다.
    Expand-Archive -LiteralPath $archive -DestinationPath $staging -Force

    # 핀이 달라는 파일이 모두 있는지 본 뒤에야 설치 자리를 건드린다.
    foreach ($name in $pin.install.PSObject.Properties.Name) {
        $source = Join-Path $staging ($name -replace '/', '\')
        if (-not (Test-Path -LiteralPath $source -PathType Leaf)) {
            throw @"
The WebView2 SDK package is missing a file the pin file asks for:
  $name
The package may not be the one the pin describes: $($pin.asset.file)
"@
        }
    }

    # 설치된 판번을 남긴다. 다음 실행이 이것을 보고 건너뛴다.
    $version = [ordered]@{
        version = $pin.version
        target  = $pin.target
        source  = $pin.source
        sha256  = $pin.asset.sha256
    }
    Clear-Installation -destination $Destination -incomplete_manifest ([ordered]@{
            version = ''
            target  = $pin.target
            source  = $pin.source
            sha256  = ''
        })

    # 패키지 안에는 .NET 어셈블리와 WinRT 투영 도구까지 들어 있다.
    # 네이티브 C++ 소비자에게 필요한 것만 평평하게 옮긴다 — 무엇을 옮길지는 핀이 정한다.
    foreach ($name in $pin.install.PSObject.Properties.Name) {
        Copy-Item -LiteralPath (Join-Path $staging ($name -replace '/', '\')) `
            -Destination (Join-Path $Destination $pin.install.$name) -Force
    }
    Write-InstallManifest -destination $Destination -manifest $version
}
finally {
    Remove-Item -LiteralPath $staging -Recurse -Force
}

$installed_bytes = (Get-ChildItem -LiteralPath $Destination -File -Recurse | Measure-Object -Property Length -Sum).Sum
Write-Output ('Installed      : {0:N1} MB' -f ($installed_bytes / 1MB))
Write-Output ''
Write-Output 'The SDK is only the build-time half. The Evergreen Runtime that actually'
Write-Output 'renders pages is installed separately, by Microsoft or by the consumer:'
Write-Output '  https://developer.microsoft.com/microsoft-edge/webview2/'
