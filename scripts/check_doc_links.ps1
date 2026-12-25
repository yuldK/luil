#requires -Version 7
# README와 설계 문서가 저장소에 있는 것만 가리키는지 확인한다. 인터넷과 설치한 SDK에 의존하지 않는다.
#  - 저장소 상대 링크, 역따옴표로 적은 파일 이름과 식별자, 소스의 줄 번호, 컴포넌트 안내의 요소 목록을 본다.
#  - 보지 못하는 것: 밑줄 없는 한 낱말 이름, 코드 울타리 안의 글, 주석에만 남은 낱말, 이름은 있으나 다른 파일에 있다고 적은 글.
param([string]$root = (Split-Path -Parent $PSScriptRoot))

$ErrorActionPreference = 'Stop'
$root = (Resolve-Path -LiteralPath $root).Path

# SDK 준비 전에는 없는 외부 헤더와 문서에 적은 예제 주소만 제외한다.
$link_exceptions = @(
    'docs/os-notification-design.md|../third_party/game-activity-prep/include/game-activity/GameActivity.h'
    'docs/single-instance-args-design.md|../third_party/game-activity-prep/include/game-activity/GameActivity.h'
    'docs/rich-edit-design.md|주소'
    'docs/tooltip-design.md|app:help'
)

# 저장소에 없어도 문서에 적을 수 있는 이름이다. luil의 이름은 넣지 않는다. 코드에 없으면 문서가 낡은 것이다.
$outside_names = @(
    @{
        reason = 'OS와 컴파일러의 SDK 헤더'
        names = @('AssertMacros.h', 'cxxabi.h', 'dns_sd.h', 'propkey.h', 'windows.h')
    }
    @{
        reason = 'Unicode가 배포하는 자료 파일'
        names = @(
            'DerivedCoreProperties.txt', 'EastAsianWidth.txt', 'GraphemeBreakProperty.txt', 'GraphemeBreakTest.txt'
            'LineBreak.txt', 'LineBreakTest.txt', 'UnicodeData.txt', 'emoji-data.txt'
        )
    }
    @{
        reason = 'Skia 패키지를 만드는 저장소와 그 패키지, NDK의 파일'
        names = @('NOTICE.json', 'VERSION.json', 'android.toolchain.cmake', 'build_skia.ps1', 'pack_skia.ps1', 'skia-prep.json', 'toolchain.json')
    }
    @{
        reason = '서브모듈로 받는 라이브러리의 파일'
        names = @('LICENCE-LGPL-2.1.txt', 'config.h', 'hmac.c', 'md4c.c', 'usha.c')
    }
    @{
        reason = '빌드가 만드는 파일과 사용자가 만드는 preset'
        names = @(
            'CMakeUserPresets.json', 'Root.plist', 'ThirdPartyNotices.plist', 'accents.h', 'library_text.h'
            'luil-config.cmake', 'third_party_notices.txt'
        )
    }
    @{
        reason = '앱이 짓는 파일의 예'
        names = @('a.json', 'a.txt', 'accent.json', 'ja.json', 'luil.txt', 'placement.txt', 'settings.txt')
    }
    @{
        reason = 'Windows Runtime의 형과 함수'
        names = @('GetHistory', 'ToastNotificationHistory', 'ToastNotifier', 'XmlDocument')
    }
    @{
        reason = 'Android의 함수, 설정 이름, 진동 기록의 상태'
        names = @('areAnimatorsEnabled', 'ignored_for_settings', 'transition_animation_scale', 'window_animation_scale')
    }
    @{
        reason = 'Skia의 형, 상수, GN 인자'
        names = @('DescriptorTableCache', 'kRangeSizesCount', 'skia_use_partition_alloc')
    }
    @{
        reason = 'Vulkan 검증 계층과 그 설정'
        names = @('khronos_validation', 'validate_sync')
    }
    @{
        reason = 'libFuzzer의 옵션, 표준 라이브러리, 공유 목록 프로토콜의 칸'
        names = @('artifact_prefix', 'current_zone', 'total_entries', 'zoned_time')
    }
    @{
        reason = '앱이 짓는 함수와 메시지의 예'
        names = @('clamp_offset', 'last_seen', 'open_help_intent', 'restore_intent', 'restore_text_intent')
    }
)

$allowed = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
foreach ($group in $outside_names)
{
    $allowed.UnionWith([string[]]$group.names)
}

# 저장소에 들어가는 파일을 git에게 묻는다. 추적하는 파일과, 무시하지 않아 다음 커밋에 들어갈 수 있는 파일이다.
#  - 폴더를 그대로 훑으면 빌드 산출물의 낱말이 코드의 낱말이 되어 그 PC에서만 통과한다.
#  - `&`로 부르면 이름을 콘솔의 코드 페이지로 읽어 ASCII 밖 이름이 깨진다. UTF-8로 읽도록 직접 띄운다.
#  - git이 없거나 작업 트리가 아니면 폴더를 그대로 훑는다.
function Get-DocumentRepositoryKeys
{
    param(
        [Parameter(Mandatory)]
        [string]$root
    )

    $git = Get-Command git -CommandType Application -ErrorAction Ignore | Select-Object -First 1
    if ($null -ne $git)
    {
        $start = [Diagnostics.ProcessStartInfo]::new($git.Source)
        foreach ($argument in @('-C', $root, 'ls-files', '-z', '--cached', '--others', '--exclude-standard'))
        {
            $start.ArgumentList.Add($argument)
        }
        $start.UseShellExecute = $false
        $start.CreateNoWindow = $true
        $start.RedirectStandardOutput = $true
        $start.RedirectStandardError = $true
        $start.StandardOutputEncoding = [Text.UTF8Encoding]::new($false)
        $process = [Diagnostics.Process]::Start($start)
        $error_text = $process.StandardError.ReadToEndAsync()
        $output = $process.StandardOutput.ReadToEnd()
        $process.WaitForExit()
        [void]$error_text.Result
        if ($process.ExitCode -eq 0)
        {
            return $output -split "`0" | Where-Object { $_ -ne '' } | Sort-Object -Unique
        }
    }

    Get-ChildItem -LiteralPath $root -File -Recurse
        | ForEach-Object { [IO.Path]::GetRelativePath($root, $_.FullName).Replace('\', '/') }
        | Sort-Object
}

# 지웠으나 아직 커밋하지 않은 파일은 git의 목록에 남아 있다.
$keys = @(Get-DocumentRepositoryKeys -root $root | Where-Object { Test-Path -LiteralPath (Join-Path $root $_) -PathType Leaf })
$documents = @($keys | Where-Object { $_ -ceq 'README.md' -or $_ -clike 'docs/*.md' })

$files_by_name = [Collections.Generic.Dictionary[string, Collections.Generic.List[string]]]::new([StringComparer]::Ordinal)
foreach ($key in $keys)
{
    $leaf = $key.Substring($key.LastIndexOf('/') + 1)
    if (-not $files_by_name.ContainsKey($leaf))
    {
        $files_by_name[$leaf] = [Collections.Generic.List[string]]::new()
    }
    $files_by_name[$leaf].Add("/$key")
}

# 코드에 있는 낱말이다. 이 script와 그 시험은 뺀다. 넣으면 허용 목록과 사례로 적은 없는 이름이 코드의 낱말이 된다.
$code_extensions = @(
    '.c', '.cmake', '.cpp', '.css', '.gradle', '.h', '.hlsl', '.hpp', '.html', '.in', '.java', '.js', '.json', '.kt', '.kts'
    '.metal', '.mm', '.plist', '.pro', '.properties', '.ps1', '.py', '.rc', '.sh', '.toml', '.txt', '.xml'
)
$code_words = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
foreach ($key in $keys)
{
    if ($key -cnotmatch '^(?:(?:include|src|examples|tests|cmake|scripts|assets)/|CMakeLists\.txt$|CMakePresets\.json$)' `
        -or $key -cin @('scripts/check_doc_links.ps1', 'tests/doc_check_tests.cmake') `
        -or [IO.Path]::GetExtension($key) -cnotin $code_extensions)
    {
        continue
    }
    $code_words.UnionWith([regex]::Split([IO.File]::ReadAllText((Join-Path $root $key)), '[^A-Za-z0-9_]+'))
}

$source_extensions = 'cmake|cpp|gradle|hpp|java|json|kts|plist|ps1|txt|xml|kt|mm|py|rc|c|h'
$file_pattern = [regex]::new("[\w./\\<>*-]*\.(?:$source_extensions)(?![\w.])")
$code_span_pattern = [regex]::new('(?<!`)(`+)(?!`)(.+?)(?<!`)\1(?!`)')
# 밑줄이 든 소문자 낱말, `::`로 이은 마디, `(`가 따르는 이름이다. 낱말의 경계는 ASCII로 본다. 한글 조사가 붙어도 이름은 끝난다.
$identifier_pattern = [regex]::new(
    '(?<![A-Za-z0-9_])(?:[a-z][a-z0-9]*(?:_[a-z0-9]+)+(?![A-Za-z0-9_])|[A-Za-z_][A-Za-z0-9_]*(?=::|\s*\()|(?<=::)[A-Za-z_][A-Za-z0-9_]*)')
# 소스 파일 이름 바로 뒤의 줄 번호만 본다. `두 줄 상태`나 문서의 줄 수처럼 파일을 가리키지 않는 숫자는 걸리지 않는다.
#  - `파일.h:12`, `파일.h#L12`, `파일.h` 12행, 파일.h(12~30줄) 같은 꼴이다. 코드가 한 줄만 바뀌어도 틀린다.
$line_citation_pattern = [regex]::new(
    '[\w-]+\.(?:cmake|cpp|hpp|java|ps1|mm|py|c|h)(?:[`)\]]*:\d+|#L\d+|[`)\]]*의?\s*\(?(?:line\s+\d+|L\d+|\d+\s*(?:[~–-]\s*\d+\s*)?(?:행|줄|번째 줄|번 줄)))')

function Test-RepositoryFileName
{
    param(
        [Parameter(Mandatory)]
        [string]$name
    )

    $path = $name.Replace('\', '/').TrimStart('<')
    # `<이름>.json`, `*_tests.cpp`, `.h`는 파일 하나의 이름이 아니다.
    if ($path -match '[<>*]')
    {
        return $true
    }
    $path = $path -replace '^(?:\.{0,2}/)+', ''
    $leaf = $path.Substring($path.LastIndexOf('/') + 1)
    if ($leaf.StartsWith('.') -or $allowed.Contains($leaf))
    {
        return $true
    }
    if (-not $files_by_name.ContainsKey($leaf))
    {
        return $false
    }
    foreach ($file in $files_by_name[$leaf])
    {
        if ($file.EndsWith("/$path", [StringComparison]::Ordinal))
        {
            return $true
        }
    }
    return $false
}

$missing = 0
$checked = 0
$skipped = 0
$stale = 0
$component_guide = 'docs/components.md'
$component_links = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
$component_words = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
foreach ($name in $documents)
{
    $full_name = Join-Path $root $name
    $directory = Split-Path -Parent $full_name
    $line = 0
    $fence = ''
    foreach ($text in [IO.File]::ReadLines($full_name))
    {
        ++$line
        foreach ($link in [regex]::Matches($text, '\]\(([^()\s]+)\)'))
        {
            $target = $link.Groups[1].Value
            if ($link_exceptions -ccontains "$name|$target")
            {
                ++$skipped
                continue
            }
            if ($target -match '^(?:#|[a-z][a-z0-9+.-]*:|//)')
            {
                continue
            }
            $relative = [Uri]::UnescapeDataString(($target -split '[?#]', 2)[0])
            $path = [IO.Path]::GetFullPath($relative, $directory)
            $resolved = [IO.Path]::GetRelativePath($root, $path).Replace('\', '/')
            ++$checked
            if ($resolved -eq '..' -or $resolved.StartsWith('../') -or [IO.Path]::IsPathRooted($resolved) -or !(Test-Path -LiteralPath $path))
            {
                Write-Output "$($name):$line -> $target"
                ++$missing
            }
            elseif ($name -ceq $component_guide)
            {
                [void]$component_links.Add($resolved)
            }
        }

        foreach ($citation in $line_citation_pattern.Matches($text))
        {
            Write-Output "$($name):$line cites a source line: $($citation.Value)"
            ++$stale
        }

        $fence_mark = [regex]::Match($text, '^\s*(?:>\s*)*(`{3,}|~{3,})')
        if ($fence_mark.Success)
        {
            $mark = $fence_mark.Groups[1].Value
            if ($fence -eq '')
            {
                $fence = $mark
            }
            elseif ($mark.StartsWith($fence, [StringComparison]::Ordinal))
            {
                $fence = ''
            }
            continue
        }
        if ($fence -ne '' -or -not $text.Contains('`'))
        {
            continue
        }

        foreach ($span in $code_span_pattern.Matches($text))
        {
            $code = $span.Groups[2].Value
            if ($name -ceq $component_guide)
            {
                $component_words.UnionWith([regex]::Split($code, '[^A-Za-z0-9_]+'))
            }
            foreach ($file in $file_pattern.Matches($code))
            {
                if (-not (Test-RepositoryFileName -name $file.Value))
                {
                    Write-Output "$($name):$line names a file that is not in the repository: $($file.Value)"
                    ++$stale
                }
            }
            foreach ($identifier in $identifier_pattern.Matches($file_pattern.Replace($code, ' ')))
            {
                if (-not $code_words.Contains($identifier.Value) -and -not $allowed.Contains($identifier.Value))
                {
                    Write-Output "$($name):$line names something that is not in the code: $($identifier.Value)"
                    ++$stale
                }
            }
        }
    }
}

# 요소 헤더와 공개 요소의 이름이 컴포넌트 안내에 모두 있어야 한다. 이름은 역따옴표로 적은 것만 센다.
#  - 기반 형을 물려받는 class만 요소로 센다. 모든 요소의 기반인 `ui_element`는 컴포넌트가 아니다.
$elements = 0
foreach ($key in $keys)
{
    if ($key -cnotmatch '^include/luil/ui/[^/]+\.h$')
    {
        continue
    }
    if ($key -clike '*_element.h' -and -not $component_links.Contains($key))
    {
        Write-Output "$component_guide does not link the element header: $key"
        ++$stale
    }
    foreach ($definition in [regex]::Matches([IO.File]::ReadAllText((Join-Path $root $key)), '(?m)^[ \t]*class (\w+_element)\b[^;:{]*:[^;{]*\{'))
    {
        ++$elements
        $element = $definition.Groups[1].Value
        if (-not $component_words.Contains($element))
        {
            Write-Output "$component_guide does not name the element: $element ($key)"
            ++$stale
        }
    }
}

Write-Output "$checked relative document links, $skipped exceptions, $missing missing."
Write-Output "$($documents.Count) documents against $($code_words.Count) code words and $elements elements, $stale stale."
if ($missing -ne 0 -or $stale -ne 0)
{
    Write-Output 'If a name belongs outside the repository, add it to $outside_names in scripts/check_doc_links.ps1 with a reason.'
    exit 1
}
exit 0
