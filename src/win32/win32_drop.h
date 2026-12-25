#pragma once

#include <windows.h>

#include <ole2.h>
#include <shellapi.h>
#include <shlobj.h>

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace luil::win32 {
    // 한 번에 읽을 경로의 상한이다.
    // DROPFILES는 색인표 없는 평평한 이중 NUL 목록이라 DragQueryFileW(index)가
    // 부를 때마다 앞에서부터 훑는다 — 전부 읽으면 O(n²)다. 상한이 없으면 수천 개를
    // 끄는 것만으로 DragEnter 한 번이 UI thread를 수십 ms에서 수 초까지 세운다.
    // 소비자(첫 경로 하나를 쓰는 붙여넣기·노트 칸)가 이보다 많이 쓰지 않으므로
    // 앞에서부터 이만큼만 읽고 나머지는 버린다.
    inline constexpr UINT max_dropped_paths { 1024 };

    // 한 번에 읽을 데이터 형식 수의 상한이다.
    // 형식 목록은 밖의 프로그램이 정하는 열거자라, 끝없이 답하는 source가 DragEnter를 세우지 못하게 묶는다.
    // 브라우저·메일·압축 프로그램이 싣는 형식은 많아야 수십 개다.
    inline constexpr std::size_t max_drag_formats { 256 };

    // HDROP의 경로 목록을 UTF-8로 읽는다.
    // 읽지 못한 항목은 건너뛰고, 목록이 max_dropped_paths보다 길면 앞에서부터
    // 그만큼만 읽는다.
    // handle의 수명은 부르는 쪽의 것이다 — WM_DROPFILES는 DragFinish,
    // 클립보드는 시스템, OLE는 STGMEDIUM이 각자 맡는다.
    [[nodiscard]] std::vector<std::u8string> dropped_file_paths(HDROP drop);

    // IDataObject에 실린 파일 목록이다 (CF_HDROP).
    // 파일이 아니거나 읽지 못하면 빈 목록이다.
    [[nodiscard]] std::vector<std::u8string> dropped_file_paths(IDataObject* data);

    // 클립보드 형식의 이름이다 (`drag_payload::formats`의 규약).
    // 표준 형식은 상수 이름(`CF_HDROP`), 등록 형식은 OS가 준 이름이다. 이름을 모르면 빈 문자열이다.
    [[nodiscard]] std::u8string clipboard_format_name(CLIPFORMAT format);
    // 이름을 클립보드 형식으로 되돌린다. 표준 상수 이름이 아니면 등록 형식으로 본다. 빈 이름이면 0이다.
    [[nodiscard]] CLIPFORMAT clipboard_format_of(std::u8string_view name);

    // IDataObject가 알리는 형식 이름들이다 (알린 순서, 같은 이름은 한 번, max_drag_formats개까지).
    // 열거를 지원하지 않는 source는 빈 목록이다.
    [[nodiscard]] std::vector<std::u8string> data_object_formats(IDataObject* data);

    // OS 끌기 하나에 실린 것이다. 들어올 때 한 번 읽는다 — DragOver에는 IDataObject가 오지 않는다.
    struct os_drag_data
    {
        // 셸이 준 경로다 (CF_HDROP). 비어 있으면 파일 끌기가 아니다.
        std::vector<std::u8string> files {};
        // 실린 형식 이름이다. 파일 끌기면 `CF_HDROP`도 든다.
        std::vector<std::u8string> formats {};

        [[nodiscard]] bool empty() const noexcept
        {
            return files.empty() && formats.empty();
        }
    };

    // 끌기에 실린 경로와 형식을 읽는다.
    [[nodiscard]] os_drag_data read_os_drag(IDataObject* data);

    // 웹 페이지가 가진 자리의 끌기를 넘겨받는 창구다 (웹뷰 host).
    // 네 호출은 OLE의 것을 그대로 옮긴다. `page`는 `drop_target_host::drop_page_at`의 답이고 `client`는 표면 client의
    // 물리 픽셀이다 — 페이지 기준으로 옮기는 것은 받는 쪽이다.
    //  - `allowed`는 페이지가 고를 수 있는 효과의 집합이고, 답은 페이지가 고른 효과다. 넘기지 못했으면 `DROPEFFECT_NONE`이다.
    class page_drop_receiver
    {
    public:
        page_drop_receiver() = default;
        page_drop_receiver(const page_drop_receiver&) = delete;
        page_drop_receiver(page_drop_receiver&&) = delete;
        page_drop_receiver& operator=(const page_drop_receiver&) = delete;
        page_drop_receiver& operator=(page_drop_receiver&&) = delete;
        virtual ~page_drop_receiver() = default;

        [[nodiscard]] virtual DWORD page_drag_entered(const std::u8string& page, IDataObject* data, DWORD key_state, POINT client, DWORD allowed) = 0;
        [[nodiscard]] virtual DWORD page_drag_moved(const std::u8string& page, DWORD key_state, POINT client, DWORD allowed) = 0;
        virtual void page_drag_left(const std::u8string& page) = 0;
        [[nodiscard]] virtual DWORD page_drag_dropped(const std::u8string& page, IDataObject* data, DWORD key_state, POINT client, DWORD allowed) = 0;
    };

    // 표면이 OS 끌기를 받는 창구다.
    // IDropTarget이 OLE의 부름을 이 훅으로 옮긴다 — COM 껍데기와 표면이 서로의
    // 형태를 모른다. 좌표는 그 표면의 client 물리 픽셀이다 (포인터 이벤트와 같은 규약).
    class drop_target_host
    {
    public:
        drop_target_host() = default;
        drop_target_host(const drop_target_host&) = delete;
        drop_target_host(drop_target_host&&) = delete;
        drop_target_host& operator=(const drop_target_host&) = delete;
        drop_target_host& operator=(drop_target_host&&) = delete;
        virtual ~drop_target_host() = default;

        // 진입·이동은 그 자리에 놓을 수 있는지, 놓기는 누가 받았는지를 답한다.
        // 거짓이면 OLE에 NONE을 답해 커서와 source가 "받지 않음"을 본다.
        [[nodiscard]] virtual bool file_drag_entered(float x, float y, os_drag_data drag) = 0;
        [[nodiscard]] virtual bool file_drag_moved(float x, float y) = 0;
        virtual void file_drag_left() = 0;
        // `data`는 `Drop`이 준 데이터 객체다. 받는 element가 그 자리에서 내용을 꺼낸다 (`ui_action_context::native_drop_data`).
        // `key_state`는 OLE가 `Drop`에 실은 그 순간의 키 상태다 (`MK_CONTROL`·`MK_SHIFT`·`MK_ALT`). 다른 프로그램에서
        // 끌어오는 동안 키보드 입력은 그쪽에 있어 이 thread의 `GetKeyState`는 낡은 값이다.
        [[nodiscard]] virtual bool file_drag_dropped(float x, float y, const os_drag_data& drag, IDataObject* data, DWORD key_state) = 0;
        // 위의 훅이나 페이지의 창구가 던져 이 끌기를 거둔다. 진단을 남길 자리다.
        //  - OLE는 창 프로시저의 방벽을 지나지 않고 부른다. 던진 것은 COM 껍데기가 거두고 여기로 한 번 알린다.
        //  - 기본은 아무 일도 하지 않는다.
        virtual void drop_failed() noexcept
        {
        }

        // 이 자리의 끌기를 가질 웹 페이지다. 빈 값이면 위의 네 훅이 받는다.
        //  - 값이 있는 자리의 끌기는 위의 훅에 가지 않고 `page_receiver`로 간다. 파일이 아닌 끌기도 그렇다.
        //  - 기본은 페이지가 없는 것이다.
        [[nodiscard]] virtual std::u8string drop_page_at(const float x, const float y)
        {
            static_cast<void>(x);
            static_cast<void>(y);
            return {};
        }
        // 그 페이지가 끌기를 받는 창구다. 없으면 `drop_page_at`을 묻지 않는다.
        [[nodiscard]] virtual page_drop_receiver* page_receiver() noexcept
        {
            return nullptr;
        }
    };

    // 창 하나의 IDropTarget이다.
    // RegisterDragDrop이 요구하는 COM 껍데기일 뿐 판단은 전부 host의 몫이다.
    // 만들기·등록·해제는 표면이 한다. STA 전용이라 참조 수는 원자가 아니다.
    //  - 셸의 끄는 그림(`IDropTargetHelper`)을 이 창 위에도 그리게 넘긴다. 넘기지 않으면 탐색기·브라우저가 끌고 온 그림이
    //    우리 창 위에서만 사라진다. 창이 없으면(test) 세우지 않는다.
    class surface_drop_target final : public IDropTarget
    {
    public:
        surface_drop_target(HWND window, drop_target_host& host) noexcept;
        surface_drop_target(const surface_drop_target&) = delete;
        surface_drop_target(surface_drop_target&&) = delete;
        surface_drop_target& operator=(const surface_drop_target&) = delete;
        surface_drop_target& operator=(surface_drop_target&&) = delete;
        virtual ~surface_drop_target();

        // IUnknown이다.
        HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** object) override;
        ULONG STDMETHODCALLTYPE AddRef() override;
        ULONG STDMETHODCALLTYPE Release() override;

        // 표면이 사라진다. 등록을 풀기 전에 부른다.
        //  - 놓기의 액션이 여는 모달 상자의 메시지 루프에서 앱이 그 창을 뺄 수 있다. 그때 이 target은 부름의 한가운데에
        //    있고, 남은 정리는 사라진 표면을 부르지 않아야 한다.
        void detach_host() noexcept;

        // IDropTarget이다.
        // 경로 목록과 형식 이름은 들어올 때 한 번 읽는다 — DragOver에는 IDataObject가 오지 않는다.
        // 경로 목록은 QueryGetData("형식이 있는가")로 대신할 수 없다: 경로 자체가 payload
        // 계약이라(os-dragdrop-design.md) 강조도 drop 실행도 그 목록을 요구한다.
        // 대신 max_dropped_paths·max_drag_formats가 이 한 번의 읽기를 유한하게 묶는다.
        //
        // effect는 [in, out]이다 — 들어오는 값이 source가 허락한 집합이므로
        // 덮어쓰기 전에 읽고 그 안에서만 고른다.
        //  - OLE의 진입·떠남은 창마다 한 번이다. 창 안에서 끌기의 임자가 tree와 웹 페이지 사이를 옮겨 가면 앞 임자의
        //    떠남과 새 임자의 진입을 여기서 낸다.
        HRESULT STDMETHODCALLTYPE DragEnter(IDataObject* data, DWORD key_state, POINTL point, DWORD* effect) override;
        HRESULT STDMETHODCALLTYPE DragOver(DWORD key_state, POINTL point, DWORD* effect) override;
        HRESULT STDMETHODCALLTYPE DragLeave() override;
        HRESULT STDMETHODCALLTYPE Drop(IDataObject* data, DWORD key_state, POINTL point, DWORD* effect) override;

    private:
        [[nodiscard]] POINT client_point(POINTL point) const noexcept;
        // 이 자리의 임자를 정해 진입·이동을 전하고 답할 효과를 돌려준다.
        [[nodiscard]] DWORD track(DWORD key_state, POINT client, DWORD allowed);
        // 이 자리를 가진 페이지다. 페이지에 넘길 데이터 객체나 창구가 없으면 빈 값이다.
        [[nodiscard]] std::u8string page_under(POINT client);
        // 페이지에 허락할 효과다.
        [[nodiscard]] DWORD page_effects(DWORD allowed) const noexcept;
        // 들어왔다고 알린 임자에게만 떠남을 알린다.
        void leave_page();
        void leave_tree();
        // 끌기 하나가 끝났다. 쥔 것을 모두 놓는다.
        void end_drag() noexcept;
        // host나 페이지가 던졌다. 알리고, 들어왔다고 들은 쪽에 떠남을 전한 뒤 끌기를 끝낸다.
        //  - 끌기가 나가지 않아도 끝낸다. 이동마다 다시 던져 같은 진단이 쌓이지 않는다. 다음 끌기는 새로 듣는다.
        void abandon_drag() noexcept;

        HWND window_ { nullptr };
        // 표면이 사라졌으면 비어 있다. host를 부른 뒤에는 다시 본다.
        drop_target_host* host_ { nullptr };
        ULONG references_ { 1 };
        // tree가 받기로 한 끌기에 실린 것이다 — 거절한 끌기는 여기 남기지 않는다.
        os_drag_data drag_ {};
        // host에게 들어왔다고 알렸고 아직 떠남·놓기가 없다. 짝 없는 떠남을 내지 않는 근거다.
        bool tree_entered_ { false };
        // 들어왔다고 알린 웹 페이지다. 빈 값이면 없다.
        std::u8string page_ {};
        // 끌기 동안 쥐는 데이터 객체다 (AddRef). `DragOver`에는 오지 않는데, 끌기가 도중에 페이지 위로 옮겨 가면
        // 페이지의 진입이 이것을 요구한다.
        IDataObject* data_ { nullptr };
        // 디스크의 파일 목록(`CF_HDROP`)이 실렸다.
        bool carries_files_ { false };
        // 셸의 끄는 그림이다. 만들지 못하면 그림만 빠진다.
        IDropTargetHelper* helper_ { nullptr };
        // 그림에 들어왔다고 알렸다. 짝인 DragLeave·Drop을 한 번 낸다.
        bool helper_entered_ { false };
    };
}
