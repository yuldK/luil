#requires -Version 7
# fetch_*.ps1이 함께 쓰는 설치 자리의 판정과 교체다. 각 스크립트가 dot-source한다.
#
# 설치 자리는 통째로 갈아 끼우므로, 비워도 되는 곳은 없는 폴더·빈 폴더·그 스크립트가 만든 설치본뿐이다.
# 설치본인지는 VERSION.json이 말한다. 손으로 빌드한 트리나 다른 파일이 든 폴더는 -Force를 주어도 건드리지 않는다.

# manifest에 없는 것을 물어도 $null로 답한다.
# StrictMode에서 없는 속성을 읽으면 예외가 난다. 판번이 다른 설치본
# (도구사슬을 적지 않던 r1)을 "다르다"로 판정하려면 이 자리가 필요하다 —
# 예외로 죽는 것과 다시 설치하는 것은 다른 일이다.
function Get-ManifestValue {
    param($manifest, [string]$path)

    $current = $manifest
    foreach ($segment in $path.Split('.')) {
        if ($null -eq $current -or
            @($current.PSObject.Properties | ForEach-Object { $_.Name }) -notcontains $segment) {
            return $null
        }
        $current = $current.$segment
    }
    return $current
}

# 설치 자리의 VERSION.json이다. 없거나 읽지 못하면 $null이다.
function Read-InstallManifest {
    param([string]$destination)

    $version_file = Join-Path $destination 'VERSION.json'
    if (-not (Test-Path -LiteralPath $version_file -PathType Leaf)) {
        return $null
    }
    try {
        return Get-Content -Raw -LiteralPath $version_file | ConvertFrom-Json
    }
    catch {
        return $null
    }
}

function Write-InstallManifest {
    param([string]$destination, $manifest)

    # CMake가 읽는 파일이라 BOM 없이 쓴다. .NET의 현재 폴더는 PowerShell의 것과 달라 전체 경로를 건넨다.
    $version_file = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath(
        (Join-Path $destination 'VERSION.json'))
    [System.IO.File]::WriteAllText($version_file, (($manifest | ConvertTo-Json -Depth 8) + "`n"),
        [System.Text.UTF8Encoding]::new($false))
}

# 설치 자리를 비워도 되는지 본다. 안 되면 아무것도 건드리지 않고 멈춘다.
# $is_installation은 VERSION.json을 받아 이 스크립트가 만든 설치본인지 답한다.
function Assert-InstallDestination {
    param([string]$destination, [scriptblock]$is_installation)

    if (-not (Test-Path -LiteralPath $destination)) {
        return
    }
    if (Test-Path -LiteralPath $destination -PathType Container) {
        if ($null -eq (Get-ChildItem -LiteralPath $destination -Force | Select-Object -First 1)) {
            return
        }
        $manifest = Read-InstallManifest -destination $destination
        if ($null -ne $manifest -and (& $is_installation $manifest)) {
            return
        }
    }
    throw @"
The destination is not a package this script installed, so it was left untouched:
  $destination
Installing replaces everything in that folder. Point -Destination at a new or empty
folder, or delete this one yourself if nothing in it is worth keeping.
"@
}

# 설치본을 비운다. 새 내용을 검증까지 마친 뒤에 부른다.
# VERSION.json은 지우지 않고 "끝나지 않은 설치"를 먼저 적는다 — 도중에 멈춰도 그 폴더가
# 설치본으로 남아 같은 명령을 다시 돌릴 수 있다.
# 설치 자리 자체는 지우지 않으므로, 그것이 junction이나 symlink여도 그대로 남는다.
# $kept_builds는 out/ 아래에서 남길 빌드 폴더의 이름이다.
function Clear-Installation {
    param([string]$destination, $incomplete_manifest, [string[]]$kept_builds = @())

    New-Item -ItemType Directory -Force -Path $destination | Out-Null
    Write-InstallManifest -destination $destination -manifest $incomplete_manifest
    foreach ($item in Get-ChildItem -LiteralPath $destination -Force) {
        if ($item.Name -eq 'VERSION.json') {
            continue
        }
        if ($kept_builds.Count -gt 0 -and $item.PSIsContainer -and $item.Name -eq 'out') {
            Get-ChildItem -LiteralPath $item.FullName -Force |
                Where-Object { $kept_builds -notcontains $_.Name } |
                Remove-Item -Recurse -Force
            continue
        }
        Remove-Item -LiteralPath $item.FullName -Recurse -Force
    }
}
