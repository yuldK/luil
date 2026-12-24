#requires -Version 7
# README와 설계 문서의 저장소 상대 링크를 확인한다. 인터넷과 설치한 SDK에 의존하지 않는다.
param([string]$root = (Split-Path -Parent $PSScriptRoot))

$ErrorActionPreference = 'Stop'
$root = (Resolve-Path -LiteralPath $root).Path
$documents = @(
    Get-Item -LiteralPath (Join-Path $root 'README.md')
    Get-ChildItem -LiteralPath (Join-Path $root 'docs') -File -Recurse -Filter '*.md'
)

# SDK 준비 전에는 없는 외부 헤더와 문서에 적은 예제 주소만 제외한다.
$exceptions = @(
    'docs/os-notification-design.md|../third_party/game-activity-prep/include/game-activity/GameActivity.h'
    'docs/single-instance-args-design.md|../third_party/game-activity-prep/include/game-activity/GameActivity.h'
    'docs/rich-edit-design.md|주소'
    'docs/tooltip-design.md|app:help'
)

$missing = 0
$checked = 0
$skipped = 0
foreach ($document in $documents)
{
    $name = [IO.Path]::GetRelativePath($root, $document.FullName).Replace('\', '/')
    $line = 0
    foreach ($text in [IO.File]::ReadLines($document.FullName))
    {
        ++$line
        foreach ($link in [regex]::Matches($text, '\]\(([^()\s]+)\)'))
        {
            $target = $link.Groups[1].Value
            if ($exceptions -ccontains "$name|$target")
            {
                ++$skipped
                continue
            }
            if ($target -match '^(?:#|[a-z][a-z0-9+.-]*:|//)')
            {
                continue
            }
            $relative = [Uri]::UnescapeDataString(($target -split '[?#]', 2)[0])
            $path = [IO.Path]::GetFullPath($relative, $document.DirectoryName)
            $resolved = [IO.Path]::GetRelativePath($root, $path).Replace('\', '/')
            ++$checked
            if ($resolved -eq '..' -or $resolved.StartsWith('../') -or [IO.Path]::IsPathRooted($resolved) -or !(Test-Path -LiteralPath $path))
            {
                Write-Output "$($name):$line -> $target"
                ++$missing
            }
        }
    }
}

Write-Output "$checked relative document links, $skipped exceptions, $missing missing."
if ($missing -ne 0)
{
    throw 'Missing local document targets.'
}
