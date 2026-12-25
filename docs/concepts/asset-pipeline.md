# 자산 파이프라인

아이콘 글꼴과 accent 카탈로그, 스타일의 배포 원본은 [`assets/`](../../assets/)에 두고, C++에서 사용하는 헤더는 빌드 시 생성한다. 원본과 생성물을 사람이 따로 편집하지 않으므로 이름과 코드포인트가 어긋나지 않는다.

## Codicons

`assets/codicons/mapping.json`은 이름과 코드포인트의 원본이다. `cmake/generate_codicons.cmake`가 이를 다음 형태의 헤더로 변환한다.

```text
assets/codicons/mapping.json
    ↓
generated/include/luil/generated/codicons.h
    inline constexpr char32_t icon_close = …;
```

생성기는 JSON 이름을 C++ 식별자로 정규화하고 충돌을 발견하면 헤더 생성 작업을 실패시킨다. `codicon.ttf`, mapping, 라이선스 파일은 `cmake/verify_codicons.cmake`의 SHA-256 검증도 통과해야 한다. 검증은 라이브러리 빌드 전과 `luil_assets_checksum` 테스트에서 수행된다. Codicons 디렉터리는 `.gitattributes`에서 줄 끝 변환을 제외해 바이트 해시를 보존한다.

생성한 헤더는 `luil::codicons` namespace의 상수를 제공한다. 앱은 생성물을 직접 편집하지 않고 mapping의 alias를 사용한다.

## Accent 카탈로그

`assets/accents.json`은 `cmake/generate_accents.cmake`가 `accents.h`로 만든다. 소비자는 configure 때 카탈로그를 바꿀 수 있다.

```cmake
set(LUIL_ACCENT_CATALOG "${PROJECT_SOURCE_DIR}/assets/accents.json"
    CACHE FILEPATH "Accent catalog JSON embedded at build time.")
```

대체 파일은 같은 스키마의 JSON 배열을 사용한다. 파일 이름은 `accent.json` 등 자유롭게 지정할 수 있다. 기본 id는 `mint`이며 `LUIL_DEFAULT_ACCENT_ID`로 바꿀 수 있다. 지정한 기본 id는 카탈로그에 반드시 있어야 한다. `system`은 OS accent용 예약 id다.

```cmake
# add_subdirectory(luil) 전에 설정한다. 기존 캐시에는 -D 옵션으로 변경한다.
set(LUIL_ACCENT_CATALOG "${CMAKE_CURRENT_SOURCE_DIR}/accent.json" CACHE FILEPATH "Accent catalog")
set(LUIL_DEFAULT_ACCENT_ID "brand" CACHE STRING "Default accent")
add_subdirectory(luil)
```

각 항목에는 `id`, `label`, `dark`, `light`가 필요하다. `swatch`는 앱이 테마 밖에서 쓰는 대표색이고 선택이다. 빠지면 어두운 쪽의 `accentSoft`다. 강조색 견본은 이 값이 아니라 테마에 적용될 `accent`를 칠한다. 두 테마 각각 `accent`, `accentHover`, `accentSoft`, `accentEmphasisFg`를 `#rrggbb`로 지정한다. `accentEmphasisFg`는 옅은 강조 바탕(고른 토글, 옅은 강조 단추) 위의 글자다. 채운 강조 바탕(기본 단추, 체크 표시, 강조 배지) 위의 글자는 표에 두지 않고 `accent`에 대고 대비가 큰 흰색이나 검정을 팔레트가 고른다 (`accent_foreground`). 기본 파일을 복사해 수정하면 된다. 알 수 없는 id의 fallback과 `appearance_settings`의 초기값에 같은 기본 id를 사용한다. 표시 이름에는 UTF-8과 따옴표·줄바꿈·역슬래시를 사용할 수 있다. `label`은 글 하나이거나 언어 맵(`{ "ko": "블루", "en": "Blue" }`)이다. 맵에는 `ko`가 있어야 하고 태그는 문자열 표의 꼴이며 틀리면 빌드가 선다. `accent_definition::label`은 `ko` 글이고 `accent_label()`이 라이브러리 언어로 고른다([흡수 문서](../i18n-adoption-design.md)).

카탈로그는 빌드 시 내장된다. JSON 변경 후 라이브러리를 다시 빌드해야 하며 설치된 바이너리의 JSON을 실행 중 읽는 기능은 아니다.

## 스타일

`assets/style.json`은 `cmake/generate_style.cmake`가 `ui_style.h`로 만들고, `luil::generated::default_style`이 [`default_ui_style()`](../../include/luil/theme/ui_style.h)의 값이다. 소비자는 configure 때 파일을 바꿀 수 있다.

```cmake
set(LUIL_STYLE "${CMAKE_CURRENT_SOURCE_DIR}/style.json" CACHE FILEPATH "Style")
add_subdirectory(luil)
```

파일은 `dark`, `light`, `tones`, `metrics` 네 객체를 가진 JSON 객체다. `dark`·`light`는 `neutral_color_palette`의 역할을 camelCase 키로 담고(`windowBackground`, `secondaryForeground`, … 그리고 `caption` 객체), 색은 `#rrggbb` 또는 `#rrggbbaa`다 — 구분선·보조 글자처럼 알파가 실린 역할이 있어 accent 카탈로그와 달리 알파를 받는다. `tones`는 accent 위에 얹는 알파(0~1)이고 `metrics`는 논리 픽셀 치수다. 키가 빠지거나 낯선 키가 있으면 생성이 실패한다 — 생성물이 `ui_style`의 지정 초기화라 struct와 어긋난 파일이 조용히 지나가지 않는다. 기본 파일을 복사해 수정하면 된다.

나중에 생긴 중립 역할과 tone은 빠져도 된다. 빠지면 아래 표의 값을 대신 써서, 이 키가 생기기 전의 JSON이 그대로 빌드된다.

| 키 | 뜻 | 빠졌을 때 |
| --- | --- | --- |
| `raisedBackground` | 배지·고정되는 묶음 머리행·토스트의 몸에 까는 뜻 없는 바탕 | `noticeBackground` (전과 같은 색이다. 붉은 notice 바탕을 걷어내려면 이 키를 적는다) |
| `thumbBackground` | 선택 묶음에서 고른 칸이 트랙 위에 뜨는 판. 트랙(`inputBackground`)보다 밝아야 한다 | `buttonPressedBackground` |
| `syntaxKeyword` · `syntaxString` · `syntaxComment` · `syntaxNumber` · `syntaxType` · `syntaxFunction` | 코드 칸의 구문 색 여섯 역할 (`text_color_role`의 keyword·string·comment·number·type·function). 키 컬러와 무관하다 | `primaryForeground` (옛 JSON은 구문 색 없이 본문색으로 그린다) |
| `placeholderForeground` | 입력 칸의 자리 표시 글. 알파까지 적는다. 입력 칸의 바탕 위에서 대비 4.5:1 이상이어야 한다 | 팔레트 합성이 `primaryForeground`에 알파 0.5를 얹는다 |
| `successAccent` | 성공 알림의 테·글리프와 추가된 줄의 바탕. 창·표면·올라온 바탕에서 대비 4.5:1 이상이어야 한다 | 팔레트 합성이 키 컬러(`accent`)를 쓴다 |
| `tones.documentChange` · `tones.documentSearch` | 문서의 추가·삭제·변경 줄 바탕의 알파와 찾은 자리 바탕의 알파 | `accent_tones`의 기본값 (0.12, 0.35) |

컴포넌트 스타일 객체(`tabBar`, `popup`, `text`, `slider`, `progress`, `choiceGroup`)는 예외로 **빠져도 된다**. 이 객체가 생기기 전의 JSON이 그대로 빌드되어야 하므로, 객체가 없거나 그 안의 키가 빠지면 struct의 기본값이다. 값은 enum 이름(camelCase, 예: `"connected"`, `"selectedOrHovered"`)과 팔레트 역할 이름(`"windowBackground"` 같은 것)이고, 낯선 키와 모르는 값은 여전히 생성을 멈춘다 ([탭 막대 스타일](../tab-bar-style-design.md)).

빌드 때 [스타일 생성기](../../cmake/generate_style.cmake)가 색·치수·컴포넌트별 키를 검사해 기본값 헤더를 만든다. 앱이 실행 중 스타일을 바꾸려면 직접 `ui_style` 값을 만들거나 이름 붙은 프리셋을 고른다.

`metrics.controls`에 적은 칸은 내장 크기 위에 덮인다. 내장 크기는 어느 플랫폼에서나 데스크톱 크기이고, `"base": "touch"`를 함께 적으면 바탕이 손가락으로 쓰는 크기(iOS 44, Android 48)다. 적은 칸은 어느 플랫폼에서나 그 숫자다.

### 프리셋

`assets/styles/<id>.json` 파일 하나가 프리셋 하나다. 형식은 스타일 JSON과 같고 `label`, `description`, `accents`를 더 적을 수 있다. 같은 생성기가 폴더 전체를 라이브러리 안의 표 하나로 만들고, 앱은 `color_schemes()`·`shape_styles()`로 목록을, `style_preset(id)`로 값을 얻는다. 파일을 더하거나 빼면 C++이나 CMake 목록을 고치지 않아도 다음 빌드에서 목록이 바뀐다.

```cmake
# 자기 폴더로 바꾼다. 빈 값이면 프리셋 없이 짓고 목록에 `default`만 선다.
set(LUIL_STYLE_PRESETS "${CMAKE_CURRENT_SOURCE_DIR}/styles" CACHE PATH "Style presets")
add_subdirectory(luil)
```

표는 설치하지 않는다. 키와 규칙은 [테마 프리셋 설계](../theme-preset-design.md)에 있다.

실행 시점에 값을 세우는 길은 [테마와 글꼴](theming.md)의 스타일 절에 있다.

## 문자열 표

`assets/strings/`의 언어 파일(`ko.json`, `en.json`)은 `cmake/generate_strings.cmake`가 라이브러리 기본 문구의 표 헤더로 만든다. 내부 표라 설치하지 않는다(`<빌드>/generated/private/luil/generated/library_text.h`). 소비자는 자기 폴더로 통째로 바꿀 수 있고, 키 집합은 저장소의 `ko.json`과 같아야 하며 기본 언어는 `ko`다. 파일을 더하면(`ja.json`) 그 언어가 선다.

```cmake
set(LUIL_STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/strings" CACHE PATH "Strings")
add_subdirectory(luil)
```

앱의 표는 같은 생성기를 `luil_add_string_table`로 자기 target에 건다. 빌드 트리와 설치본에서 같다. 원본 꼴, 생성기 검사, 조회는 [문자열 표](../i18n-design.md)에 있다.

```cmake
luil_add_string_table(my_app NAME app_strings DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/strings" BASE en)
```
