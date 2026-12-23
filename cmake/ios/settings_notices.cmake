include_guard(GLOBAL)

# 고지 글(`luil_generate_third_party_notices`의 산출물)을 iOS 설정 앱의 하위 화면 plist로 옮긴다
# (docs/concepts/consumer-contract.md의 "제3자 고지").
#
#   luil_ios_write_settings_notices(<고지 글> <출력 plist>)
#
# 앱은 출력 파일을 `Settings.bundle`에 넣고, `Root.plist`에 `File`이 그 파일 이름(확장자 없이)인
# `PSChildPaneSpecifier`를 둔다.
#  - 전문은 길어 `FooterText` 하나에 넣으면 설정 앱이 그 글 전체를 view 하나로 그려야 한다. 그래서 문단 경계에서
#    묶음(`PSGroupSpecifier`)을 나눈다. 한 묶음은 4000 byte를 넘지 않는다. 넘는 줄 하나는 통째로 둔다 —
#    UTF-8 글자 가운데를 자르지 않으려고 줄바꿈에서만 나눈다.
function(luil_ios_write_settings_notices notices_file output_plist)
    set(limit 4000)
    file(READ "${notices_file}" rest)
    # 라이선스 원문의 쪽 나눔(FF)은 XML 1.0에서 허용되지 않는다.
    string(ASCII 12 page_break)
    string(REPLACE "${page_break}" "\n" rest "${rest}")

    set(groups "")
    while(NOT rest STREQUAL "")
        string(SUBSTRING "${rest}" 0 1 first)
        if(first STREQUAL "\n" OR first STREQUAL "\r")
            string(SUBSTRING "${rest}" 1 -1 rest)
            continue()
        endif()

        set(cut -1)
        string(LENGTH "${rest}" length)
        if(length GREATER limit)
            string(SUBSTRING "${rest}" 0 ${limit} head)
            string(FIND "${head}" "\n\n" cut REVERSE)
            if(cut EQUAL -1)
                string(FIND "${head}" "\n" cut REVERSE)
            endif()
            if(cut EQUAL -1)
                string(FIND "${rest}" "\n" cut)
            endif()
        endif()
        if(cut EQUAL -1)
            set(chunk "${rest}")
            set(rest "")
        else()
            string(SUBSTRING "${rest}" 0 ${cut} chunk)
            string(SUBSTRING "${rest}" ${cut} -1 rest)
        endif()

        string(REPLACE "&" "&amp;" chunk "${chunk}")
        string(REPLACE "<" "&lt;" chunk "${chunk}")
        string(REPLACE ">" "&gt;" chunk "${chunk}")
        string(APPEND groups
            "        <dict>\n"
            "            <key>Type</key><string>PSGroupSpecifier</string>\n"
            "            <key>FooterText</key><string>${chunk}</string>\n"
            "        </dict>\n")
    endwhile()

    # 내용이 같으면 출력 파일을 건드리지 않아, 다시 configure해도 앱을 다시 링크하지 않는다.
    file(WRITE "${output_plist}.in"
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
        "<plist version=\"1.0\">\n"
        "<dict>\n"
        "    <key>PreferenceSpecifiers</key>\n"
        "    <array>\n"
        "${groups}"
        "    </array>\n"
        "</dict>\n"
        "</plist>\n")
    configure_file("${output_plist}.in" "${output_plist}" COPYONLY)
endfunction()
