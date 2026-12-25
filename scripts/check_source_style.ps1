#requires -Version 7
[CmdletBinding()]
param(
    [string]$root = (Join-Path $PSScriptRoot '..')
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$resolved_root = (Resolve-Path -LiteralPath $root).Path
$utf8 = [System.Text.UTF8Encoding]::new($false, $true)
# worktrees는 도구가 만든 임시 작업 트리(체크아웃)라 원본과 같은 파일이 다시 들어 있다.
# 원본을 검사하면 충분하므로 제외한다.
$excluded_directories = @('.git', '.vs', 'bin', 'build', 'third_party', 'vcpkg_installed', 'worktrees')
$checked_extensions = @('.cmake', '.cpp', '.h', '.json', '.md', '.mm', '.ps1', '.rc', '.version-list', '.xml')
$special_names = @('.clang-format', '.clang-tidy', '.editorconfig', '.gitattributes', '.gitignore', 'CMakeLists.txt')
$errors = [System.Collections.Generic.List[string]]::new()

# 주석·문자열 밖의 코드만 보는 두 규칙이다.
#  - 여러 줄 블록의 닫는 `}`는 제 줄에 혼자 선다.
#  - 여러 줄 식을 끊을 때 `&&`·`||`는 줄 끝이 아니라 다음 줄 처음에 둔다.
# 주석과 문자열의 글을 빈칸으로 지운 코드를 돌려준다 (자리와 줄은 원문 그대로다).
function Add-CodeLayoutErrors {
    param(
        [Parameter(Mandatory)]
        [string]$text,

        [Parameter(Mandatory)]
        [string]$relative,

        [Parameter(Mandatory)]
        [AllowEmptyCollection()]
        [System.Collections.Generic.List[string]]$errors,

        [switch]$skip_closing_brace
    )

    $brace_lines = [System.Collections.Generic.Stack[int]]::new()
    $state = 'code'
    $escaped_state = ''
    $raw_terminator = ''
    $line_number = 1
    $line_start = 0
    $code = $text.ToCharArray()

    for ($index = 0; $index -lt $text.Length; $index++) {
        $character = $text[$index]
        if ($character -eq "`n") {
            $line_number++
            $line_start = $index + 1
            if ($state -eq 'line_comment') {
                $state = 'code'
            }
            elseif ($state -eq 'escape') {
                $state = $escaped_state
            }
            continue
        }

        if ($state -ne 'code') {
            $code[$index] = ' '
        }
        if ($state -eq 'line_comment') {
            continue
        }
        if ($state -eq 'block_comment') {
            if ($character -eq '*' -and $index + 1 -lt $text.Length -and
                $text[$index + 1] -eq '/') {
                $state = 'code'
                $index++
                $code[$index] = ' '
            }
            continue
        }
        if ($state -eq 'raw_string') {
            if ($index + $raw_terminator.Length -le $text.Length -and
                $text.Substring($index, $raw_terminator.Length) -ceq $raw_terminator) {
                $state = 'code'
                $index += $raw_terminator.Length - 1
            }
            continue
        }
        if ($state -eq 'escape') {
            $state = $escaped_state
            continue
        }
        if ($state -eq 'string') {
            if ($character -eq '\') {
                $escaped_state = 'string'
                $state = 'escape'
            }
            elseif ($character -eq '"') {
                $state = 'code'
            }
            continue
        }
        if ($state -eq 'character') {
            if ($character -eq '\') {
                $escaped_state = 'character'
                $state = 'escape'
            }
            elseif ($character -eq "'") {
                $state = 'code'
            }
            continue
        }

        $next_character = if ($index + 1 -lt $text.Length) { $text[$index + 1] } else { '' }
        if ($character -eq '/' -and $next_character -eq '/') {
            $state = 'line_comment'
            $code[$index] = ' '
            $index++
            $code[$index] = ' '
            continue
        }
        if ($character -eq '/' -and $next_character -eq '*') {
            $state = 'block_comment'
            $code[$index] = ' '
            $index++
            $code[$index] = ' '
            continue
        }
        # 대소문자를 가린다. 가리지 않으면 `operator""_px`의 끝 글자 r이 raw string을 열어 그 뒤의 위반을 놓친다.
        if ($character -ceq 'R' -and $next_character -eq '"') {
            $delimiter_start = $index + 2
            $delimiter_end = $text.IndexOf('(', $delimiter_start)
            if ($delimiter_end -ge $delimiter_start -and $delimiter_end - $delimiter_start -le 16) {
                $delimiter = $text.Substring($delimiter_start, $delimiter_end - $delimiter_start)
                if ($delimiter -notmatch '[\s\\()]') {
                    $raw_terminator = ')' + $delimiter + '"'
                    $state = 'raw_string'
                    $index = $delimiter_end
                    continue
                }
            }
        }
        if ($character -eq '"') {
            $state = 'string'
            continue
        }
        if ($character -eq "'") {
            # 숫자의 자리 구분(`1'000`)은 문자 리터럴을 열지 않는다. 연다고 읽으면 그 뒤에서 코드와 글이
            # 뒤집혀 위반을 놓친다. `u8'x'`의 8처럼 이름 안에 있는 숫자는 숫자의 시작이 아니다.
            if ($text.Substring($line_start, $index - $line_start) -match "(?<!\w)[0-9][\w.']*$") {
                continue
            }
            $state = 'character'
            continue
        }
        if (($character -eq '&' -or $character -eq '|') -and $next_character -eq $character) {
            $line_end = $text.IndexOf("`n", $index)
            if ($line_end -lt 0) {
                $line_end = $text.Length
            }
            $rest = $text.Substring($index + 2, $line_end - $index - 2).Trim()
            if ($rest -eq '' -or $rest.StartsWith('//') -or $rest.StartsWith('/*')) {
                $errors.Add(
                    "$relative`:$line_number`: A line must not end with '$character$character'; start the next line with it.")
            }
            $index++
            continue
        }
        if ($character -eq '{') {
            $brace_lines.Push($line_number)
            continue
        }
        if ($character -eq '}' -and $brace_lines.Count -gt 0) {
            $opening_line = $brace_lines.Pop()
            if (-not $skip_closing_brace -and $opening_line -ne $line_number) {
                $line_prefix = $text.Substring($line_start, $index - $line_start)
                if ($line_prefix -match '\S') {
                    $errors.Add(
                        "$relative`:$line_number`: The closing brace of a multiline block must be on its own line.")
                }
            }
        }
    }
    return [string]::new($code)
}

# 타입과 namespace의 이름은 snake_case다. 우리가 이름을 짓는 자리, 곧 몸통이 있는 정의만 본다.
#  - 전방 선언(`class SkFont;`)은 바깥 라이브러리와 SDK의 이름을 그대로 적는 자리다.
#  - 주석과 문자열을 지운 코드에 댄다. 이름과 `{` 사이에는 특수화 인자, `final`, 상속 목록이나 바탕 형만 온다.
#  - Objective-C의 `@interface`·`@implementation`은 그 언어의 관례를 따르므로 보지 않는다.
$name_definition_pattern = '\b(?:namespace|class|struct|enum\s+class)\s+(?:(?:\[\[[^\]]*\]\]|alignas\([^)]*\))\s*)*' +
    '([A-Za-z_]\w*(?:::[A-Za-z_]\w*)*)\s*(?:<[^;{}]*>\s*)?(?:final\b\s*)?(?::(?!:)[^;{}]*)?\{'

# 바깥 라이브러리의 이름공간을 열거나 그 template을 특수화하는 자리는 그쪽의 이름을 쓸 수밖에 없다.
$external_names = @(
    # Skia: 헤더를 끌어오지 않고 전방 선언하려고 연다.
    'SkOpts', 'SkShapers', 'VulkanMemoryAllocators',
    # Catch2: 시험이 값을 글로 찍는 특수화다.
    'Catch', 'StringMaker'
)

function Add-NameErrors {
    param(
        [Parameter(Mandatory)]
        [AllowEmptyString()]
        [string]$code,

        [Parameter(Mandatory)]
        [string]$relative,

        [Parameter(Mandatory)]
        [AllowEmptyCollection()]
        [System.Collections.Generic.List[string]]$errors
    )

    foreach ($definition in [regex]::Matches($code, $name_definition_pattern)) {
        foreach ($identifier in $definition.Groups[1].Value -split '::') {
            # 대소문자를 가리는 연산자만 쓴다. `-notmatch`와 `-notcontains`는 가리지 않아 규칙이 죽는다.
            if ($identifier -cnotmatch '^[a-z][a-z0-9]*(?:_[a-z0-9]+)*$' -and $external_names -cnotcontains $identifier) {
                $line_number = 1 + ([regex]::Matches($code.Substring(0, $definition.Index), "`n")).Count
                $errors.Add("$relative`:$line_number`: Type or namespace is not snake_case: $identifier")
            }
        }
    }
}

# nlohmann/json을 값 하나로 중괄호 초기화하는 자리를 찾는다.
# `json x { y }`·`auto x { j }`는 MSVC에서 복사지만 clang·gcc에서는 initializer_list 생성자가
# 이겨 원소 하나짜리 배열 `[y]`가 된다. 형이 글자로 보이는 자리만 잡는다 — 함수가 돌려준
# json을 `auto`로 받는 자리는 못 보므로 scripts/make_json_brace_trap.ps1의 진단 헤더가 맡는다.
#  - `json o { { "k", v } }`(객체)와 `json x {}`는 걸리지 않는다. 원소 하나짜리 배열은 `json::array({ v })`로 쓴다.
#  - `//` 뒤의 글은 보지 않는다.
$json_brace_patterns = @(
    # `json x { y }`·`nlohmann::json member_ { other }`
    '(?<![\w:])(?:nlohmann::)?(?:ordered_)?json\s+[A-Za-z_]\w*\s*\{\s*[^\s{}]',
    # `auto v { json::array() }`·`auto p { nlohmann::json::parse(text) }`
    '\bauto\s+[A-Za-z_]\w*\s*\{\s*(?:nlohmann::)?(?:ordered_)?json\s*(?:::|\{|\()',
    # `auto v { *body.json }`·`auto v { (*body.json)["a"] }`·`auto v { body.json->at("a") }`
    '\bauto\s+[A-Za-z_]\w*\s*\{\s*(?:\(\s*)?\*\s*[\w.>-]*\bjson\b',
    '\bauto\s+[A-Za-z_]\w*\s*\{\s*[\w.>-]*\.json\s*->'
)

function Add-JsonBraceErrors {
    param(
        [Parameter(Mandatory)]
        [string]$text,

        [Parameter(Mandatory)]
        [string]$relative,

        [Parameter(Mandatory)]
        [AllowEmptyCollection()]
        [System.Collections.Generic.List[string]]$errors
    )

    foreach ($pattern in $json_brace_patterns) {
        foreach ($match in [regex]::Matches($text, $pattern)) {
            $line_start = if ($match.Index -gt 0) { $text.LastIndexOf("`n", $match.Index - 1) + 1 } else { 0 }
            if ($text.Substring($line_start, $match.Index - $line_start).Contains('//')) {
                continue
            }
            $line_number = 1 + ([regex]::Matches($text.Substring(0, $match.Index), "`n")).Count
            $errors.Add(
                "$relative`:$line_number`: Brace-initializing a nlohmann::json from one value makes a one-element array on clang/gcc; use '='.")
        }
    }
}

function Get-RelativeKey {
    param(
        [Parameter(Mandatory)]
        [string]$root,

        [Parameter(Mandatory)]
        [string]$path
    )

    return ([System.IO.Path]::GetRelativePath($root, $path)) -replace '\\', '/'
}

# git이 무시하라고 한 파일을 골라낸다.
#
# 저장소가 줄 끝을 정할 수 없는 파일이 검사를 깨뜨리면 깨진 검사가 신호를 잃는다.
# 도구가 만드는 로컬 설정이 그 자리다 — 도구가 다시 쓸 때마다 되살아나므로
# 손으로 고쳐 두는 것으로는 끝나지 않는다.
#  - 무시 목록을 여기에 다시 적지 않고 git에게 묻는다. 목록이 두 벌이 되면 언젠가
#    어긋나고, `.gitignore`만 베끼면 사용자 전역 설정에서 온 것을 놓친다.
#  - 후보 경로만 물어본다. 무시되는 것을 전부 열어 보면 build 트리까지 센다.
#  - 경로는 인자로 넘긴다. `--stdin`은 PowerShell이 줄 끝에 붙이는 CR가 경로의
#    일부가 되어 아무것도 맞히지 못한다. 명령줄 길이 때문에 batch로 나눈다.
#  - git이 없거나 작업 트리가 아니면 아무것도 빼지 않는다 (예전 동작 그대로).
function Get-IgnoredKeys {
    param(
        [Parameter(Mandatory)]
        [string]$root,

        [Parameter(Mandatory)]
        [AllowEmptyCollection()]
        [string[]]$keys
    )

    $ignored = [System.Collections.Generic.HashSet[string]]::new()
    if ($keys.Count -eq 0 -or $null -eq (Get-Command git -ErrorAction Ignore)) {
        return ,$ignored
    }

    $inside = & git -C $root rev-parse --is-inside-work-tree 2>$null
    if ($LASTEXITCODE -ne 0 -or $inside -ne 'true') {
        return ,$ignored
    }

    $batch_size = 200
    for ($start = 0; $start -lt $keys.Count; $start += $batch_size) {
        $last = [System.Math]::Min($start + $batch_size, $keys.Count) - 1
        $batch = $keys[$start..$last]
        # quotePath를 끄지 않으면 ASCII 밖 경로가 따옴표에 싸여 돌아와 맞지 않는다.
        foreach ($key in (& git -C $root -c core.quotePath=false check-ignore -- @batch 2>$null)) {
            [void]$ignored.Add($key)
        }
    }
    return ,$ignored
}

# 저장소에 들어가는 파일 전부를 git에게 묻는다. 추적하는 파일과, 무시하지 않아 다음 커밋에 들어갈 수 있는 파일이다.
#  - 서브모듈의 안은 나오지 않는다. 그쪽의 파일은 이 저장소의 것이 아니다.
#  - `&`로 부르면 이름을 콘솔의 코드 페이지로 읽어 ASCII 밖 이름이 깨진다. UTF-8로 읽도록 직접 띄운다.
#  - git이 없거나 작업 트리가 아니면 $null이다.
function Get-RepositoryKeys {
    param(
        [Parameter(Mandatory)]
        [string]$root
    )

    $git = Get-Command git -CommandType Application -ErrorAction Ignore | Select-Object -First 1
    if ($null -eq $git) {
        return $null
    }

    $start = [System.Diagnostics.ProcessStartInfo]::new($git.Source)
    foreach ($argument in @('-C', $root, 'ls-files', '-z', '--cached', '--others', '--exclude-standard')) {
        $start.ArgumentList.Add($argument)
    }
    $start.UseShellExecute = $false
    $start.CreateNoWindow = $true
    $start.RedirectStandardOutput = $true
    $start.RedirectStandardError = $true
    $start.StandardOutputEncoding = [System.Text.UTF8Encoding]::new($false)
    $process = [System.Diagnostics.Process]::Start($start)
    $error_text = $process.StandardError.ReadToEndAsync()
    $output = $process.StandardOutput.ReadToEnd()
    $process.WaitForExit()
    [void]$error_text.Result
    if ($process.ExitCode -ne 0) {
        return $null
    }
    return ,@($output -split "`0" | Where-Object { $_ -ne '' })
}

# 사용자 홈 폴더의 경로에는 계정 이름이 든다. 공개한 이력에서는 지우기 어려우므로 글 파일이면 종류를 가리지 않고 본다.
#  - 드라이브 문자로 시작하는 경로를 모두 막지는 않는다. 도구의 기본 설치 경로와 시험에 넣는 지어낸 경로는 적어도 된다.
#  - 구분자는 여럿일 수 있다 (C++·JSON 문자열의 `\\\\`). `<user>`, `$USER`, `%USERNAME%` 같은 자리표시자는 이름으로 치지 않는다.
#  - 이름은 빈칸 앞까지만 읽는다. 더 읽으면 경로 뒤의 문장까지 이름이 된다.
$home_path_pattern = [regex]::new('(?:(?i:[a-z]:[\\/]+Users)|/Users|/home)[\\/]+([\w-]+(?:\.[\w-]+)*)')

# 시험이 쓰는 지어낸 이름이다. `a`는 빈칸 든 이름(`a b`)의 앞이고, `Public`은 Windows의 공용 폴더다.
$made_up_accounts = @('a', 'app', 'me', 'Public', 'someone')

# 웹 주소의 경로 마디(`https://host/home/guide`)는 이 기기의 경로가 아니다.
#  - 웹 주소는 `http`, `https`, `ws`, `wss`뿐이다. 다른 주소(`file:`, `ssh:`, `sftp:`, `smb:` 등)는 이 기기나 원격 작업 환경의 경로를 싣는다.
#  - 빈칸이나 따옴표 뒤부터 찾은 자리까지가 `scheme://host`와 경로 마디뿐일 때만 그렇게 본다.
#    주소 뒤에 쉼표나 `=`로 붙여 쓴 경로(`url=…,path=/home/…`)는 이 기기의 경로다.
$web_address_prefix_pattern = [regex]::new(
    '(?<![A-Za-z0-9+.-])(?i:https?|wss?)://[^/\\\s"''<>,;=()\[\]{}|]+(?:/[^\s"''<>,;=()\[\]{}|]*)?\z')
$token_breaks = [char[]]@(' ', "`t", "`r", "`n", '"', "'", '<', '>')

# 저장소 안의 상대 경로(`../demo/home/guide`)에 든 마디도 홈 폴더가 아니다.
#  - 앞에 이어 쓴 글자가 경로 마디뿐일 때만 그렇게 본다. `/`로 시작하거나 `:`, `$`, `~`가 들면 절대 경로다.
#  - `-I/home/…`처럼 옵션에 붙여 쓴 경로와 드라이브 문자 마디(`mnt/c/Users/…`)는 이 기기의 경로다.
#  - 글자는 ASCII만 받는다. 한글 문장에 빈칸 없이 붙여 쓴 경로를 상대 경로로 읽지 않는다.
$relative_prefix_pattern = [regex]::new(
    '^(?!(?:.*/)?[A-Za-z]\z)(?:\.{1,2}|[A-Za-z0-9_.][A-Za-z0-9_.-]*)(?:/[A-Za-z0-9_.-]+)*\z')
$path_breaks = [char[]]($token_breaks + [char[]]@('`', '(', ')', '[', ']', '{', '}', ',', ';', '=', '|'))

# 그 상대 경로가 저장소를 벗어나면(`../../../home/…`) 이 기기의 홈 폴더를 가리킬 수 있어 상대 경로로 치지 않는다.
function Test-RepositoryRelativePrefix {
    param(
        [Parameter(Mandatory)]
        [string]$root,

        [Parameter(Mandatory)]
        [string]$path,

        [Parameter(Mandatory)]
        [AllowEmptyString()]
        [string]$prefix
    )

    if (-not $relative_prefix_pattern.IsMatch($prefix)) {
        return $false
    }
    $target = [System.IO.Path]::GetFullPath($prefix, [System.IO.Path]::GetDirectoryName($path))
    $relative = Get-RelativeKey -root $root -path $target
    return -not ($relative -eq '..' -or $relative.StartsWith('../') -or [System.IO.Path]::IsPathRooted($relative))
}

function Add-HomePathErrors {
    param(
        [Parameter(Mandatory)]
        [string]$root,

        [Parameter(Mandatory)]
        [string]$path,

        [Parameter(Mandatory)]
        [string]$relative,

        [Parameter(Mandatory)]
        [AllowEmptyCollection()]
        [System.Collections.Generic.List[string]]$errors
    )

    $bytes = [System.IO.File]::ReadAllBytes($path)
    # git처럼 앞부분에 0 바이트가 있으면 글이 아니라고 본다.
    if ([System.Array]::IndexOf($bytes, [byte]0, 0, [System.Math]::Min($bytes.Length, 8000)) -ge 0) {
        return
    }
    $text = [System.Text.Encoding]::UTF8.GetString($bytes)
    foreach ($match in $home_path_pattern.Matches($text)) {
        $account = $match.Groups[1].Value
        if ($made_up_accounts -ccontains $account) {
            continue
        }
        $token_start = if ($match.Index -gt 0) { $text.LastIndexOfAny($token_breaks, $match.Index - 1) + 1 } else { 0 }
        if ($web_address_prefix_pattern.IsMatch($text.Substring($token_start, $match.Index - $token_start))) {
            continue
        }
        $path_start = if ($match.Index -gt 0) { $text.LastIndexOfAny($path_breaks, $match.Index - 1) + 1 } else { 0 }
        if ($match.Value.StartsWith('/') -and
            (Test-RepositoryRelativePrefix -root $root -path $path -prefix $text.Substring($path_start, $match.Index - $path_start))) {
            continue
        }
        $line_number = 1 + ([regex]::Matches($text.Substring(0, $match.Index), "`n")).Count
        $errors.Add("$relative`:$line_number`: Home folder path of '$account' found; write a relative path or a placeholder such as <user>.")
    }
}

# -Force가 있어야 Windows 밖에서도 점으로 시작하는 파일을 본다. Unix의 Get-ChildItem은 그런 이름을
# 숨김으로 보고 건너뛰어, `$special_names`의 `.gitattributes`·`.gitignore`·`.clang-format`이 조용히 빠진다.
$own_files = @(Get-ChildItem -LiteralPath $resolved_root -Recurse -File -Force | Where-Object {
    $relative = [System.IO.Path]::GetRelativePath($resolved_root, $_.FullName)
    $segments = $relative -split '[\\/]'
    $is_excluded = $false
    foreach ($directory in $excluded_directories) {
        if ($segments -contains $directory) {
            $is_excluded = $true
            break
        }
    }
    if ($relative -like 'assets\codicons\*' -or $relative -like 'assets/codicons/*') {
        $is_excluded = $true
    }
    -not $is_excluded
})
$candidates = @($own_files | Where-Object {
    $relative = [System.IO.Path]::GetRelativePath($resolved_root, $_.FullName)
    ($_.Extension -in $checked_extensions) -or ($_.Name -in $special_names) -or
        ($relative -match '^docs[\\/]reviews[\\/].+\.html$')
})

$ignored_keys = Get-IgnoredKeys -root $resolved_root -keys @($candidates | ForEach-Object { Get-RelativeKey -root $resolved_root -path $_.FullName })
$files = @($candidates | Where-Object { -not $ignored_keys.Contains((Get-RelativeKey -root $resolved_root -path $_.FullName)) })

foreach ($file in $files) {
    $relative = [System.IO.Path]::GetRelativePath($resolved_root, $file.FullName)
    $bytes = [System.IO.File]::ReadAllBytes($file.FullName)
    if ($bytes.Length -ge 3 -and $bytes[0] -eq 0xEF -and $bytes[1] -eq 0xBB -and
        $bytes[2] -eq 0xBF) {
        $errors.Add("$relative`: UTF-8 BOM found.")
    }

    try {
        $text = $utf8.GetString($bytes)
    }
    catch {
        $errors.Add("$relative`: Invalid UTF-8.")
        continue
    }

    # 실패 로그에 남은 개인 작업 경로나 세션 주소를 공개 보고서와 함께 배포하지 않는다.
    if ($relative -match '^docs[\\/]reviews[\\/]' -and
        $text -match '(?i)(?<![a-z0-9])[a-z]:[\\/]|/(?:Users|home)/[^/\s]+/|\bsession_[a-z0-9_-]{12,}\b') {
        $errors.Add("$relative`: Local path or session identifier found in review report.")
    }
    if ($file.Extension -eq '.html') {
        continue
    }

    if ($text -match '(?<!\r)\n' -or $text -match '\r(?!\n)') {
        $errors.Add("$relative`: Non-CRLF line ending found.")
    }
    if ($text.Contains("`t")) {
        $errors.Add("$relative`: Tab character found.")
    }
    if ($text -match '[ ]+\r\n') {
        $errors.Add("$relative`: Trailing whitespace found.")
    }

    # `.mm`은 clang만 컴파일하는 C++다. 같은 규칙을 본다.
    if ($file.Extension -in @('.cpp', '.h', '.mm')) {
        if ($text -cmatch 'template[ \t]*<[^\r\n]+>[ \t]+\S') {
            $errors.Add("$relative`: A template declaration and its signature must be on separate lines.")
        }
        $code = Add-CodeLayoutErrors -text $text -relative $relative -errors $errors -skip_closing_brace:($file.Extension -eq '.mm')
        Add-NameErrors -code $code -relative $relative -errors $errors
        Add-JsonBraceErrors -text $text -relative $relative -errors $errors
        # 빈 몸통은 선언과 같은 줄의 `{}`이거나 `{`와 `}`가 각자 제 줄이다. 줄을 바꾼 뒤 합치지 않는다.
        foreach ($empty_body in [regex]::Matches($text, '(?m)^[ ]*\{\};?[ ]*\r?$')) {
            $empty_line = 1 + ([regex]::Matches($text.Substring(0, $empty_body.Index), "`n")).Count
            $errors.Add("$relative`:$empty_line`: An empty body on its own line must put '{' and '}' on separate lines.")
        }
    }
}

$repository_keys = Get-RepositoryKeys -root $resolved_root
if ($null -eq $repository_keys) {
    $repository_keys = @($own_files | ForEach-Object { Get-RelativeKey -root $resolved_root -path $_.FullName })
}
foreach ($key in $repository_keys) {
    $path = Join-Path $resolved_root $key
    # 서브모듈의 자리와, 지웠지만 아직 커밋하지 않은 파일은 읽을 것이 없다.
    if (Test-Path -LiteralPath $path -PathType Leaf) {
        Add-HomePathErrors -root $resolved_root -path $path -relative $key -errors $errors
    }
}

# 보지 않는 규칙이 있으면 통과든 실패든 그렇다고 말한다. 말없이 건너뛰면 본 것으로 읽힌다.
#  - `.mm`의 닫는 `}`: Apple 소스는 여러 줄 중괄호 초기화를 식 끝에서 닫는 자리가 많아 아직 보지 않는다.
$mm_count = @($files | Where-Object { $_.Extension -eq '.mm' }).Count
if ($mm_count -gt 0) {
    Write-Host "Not checked in $mm_count .mm file(s): the closing brace of a multiline block."
}

# 종료 코드를 두 갈래 모두에서 **명시로** 정한다.
# 이 script는 네이티브 명령을 부르지 않아 스스로는 $LASTEXITCODE를 세우지 않는다.
# 그래서 -File이 아니라 호출 연산자(`& script.ps1`)로 부르면, 부르는 쪽이 읽는
# $LASTEXITCODE가 그 session에서 **앞서 돈 다른 명령**의 값 그대로 남는다 —
# 검사는 통과했는데 부르는 쪽은 실패로 읽는다. exit가 그 자리를 덮는다.
#  - throw 대신 메시지 한 줄로 끝내는 이유도 같다. throw는 위반 목록 뒤에
#    PowerShell 예외 덩어리를 붙여, 무엇이 틀렸는지가 그 밑에 묻힌다.
if ($errors.Count -gt 0) {
    $errors | ForEach-Object { Write-Host $_ -ForegroundColor Red }
    Write-Host "Source style check failed: $($errors.Count) violation(s)" -ForegroundColor Red
    exit 1
}

Write-Host "Source style check passed: $($files.Count) file(s)"
exit 0

