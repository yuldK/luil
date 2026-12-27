#include "win32/win32_tsf_input.h"

#include "luil/text/text_edit.h"
#include "luil/ui/number_input.h"
#include "luil/ui/text_area_element.h"
#include "luil/win32/win32_window.h"

#include <imm.h>
#include <msctf.h>
#include <objbase.h>
#include <olectl.h>
#include <textstor.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <mutex>
#include <new>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

// TSF는 문서를 **ACP(UTF-16 코드 단위)**로만 다루고 그림자 문서는 UTF-8이다.
// 단위가 섞이면 조합이 엉뚱한 자리에 들어가므로 경계 변환을 못박는다.
// COM에 기대지 않는 순수 부분이라 test가 가능하다.
TEST_CASE("ACP offsets count UTF-16 code units", "[win32][tsf]")
{
    constexpr std::u8string_view latin { u8"abc" };
    REQUIRE(luil::win32::acp_length(latin) == 3);
    REQUIRE(luil::win32::acp_from_utf8(latin, 2) == 2);

    // 한글은 UTF-8 3바이트 · UTF-16 1단위다.
    constexpr std::u8string_view hangul { u8"한글" };
    REQUIRE(hangul.size() == 6u);
    REQUIRE(luil::win32::acp_length(hangul) == 2);
    REQUIRE(luil::win32::acp_from_utf8(hangul, 3) == 1);

    // 이모지는 UTF-8 4바이트 · UTF-16 2단위(surrogate 쌍)다.
    constexpr std::u8string_view emoji { u8"a😀b" };
    REQUIRE(emoji.size() == 6u);
    REQUIRE(luil::win32::acp_length(emoji) == 4);
    REQUIRE(luil::win32::acp_from_utf8(emoji, 1) == 1);
    REQUIRE(luil::win32::acp_from_utf8(emoji, 5) == 3);
}

TEST_CASE("ACP offsets convert back to UTF-8 byte offsets", "[win32][tsf]")
{
    constexpr std::u8string_view text { u8"a한😀b" };
    // a(1) 한(3) 😀(4) b(1) = 9바이트, ACP는 1 + 1 + 2 + 1 = 5단위다.
    REQUIRE(text.size() == 9u);
    REQUIRE(luil::win32::acp_length(text) == 5);

    for (const long acp : { 0, 1, 2, 4, 5 })
        REQUIRE(luil::win32::acp_from_utf8(text, luil::win32::utf8_from_acp(text, acp)) == acp);

    REQUIRE(luil::win32::utf8_from_acp(text, 0) == 0u);
    REQUIRE(luil::win32::utf8_from_acp(text, 1) == 1u);
    REQUIRE(luil::win32::utf8_from_acp(text, 2) == 4u);
    REQUIRE(luil::win32::utf8_from_acp(text, 4) == 8u);
    REQUIRE(luil::win32::utf8_from_acp(text, 5) == 9u);
}

TEST_CASE("ACP inside a surrogate pair falls back to the character start", "[win32][tsf]")
{
    constexpr std::u8string_view text { u8"a😀b" };
    // ACP 2는 이모지의 뒤쪽 surrogate다.
    // 그 자리를 byte offset으로 옮기면 4바이트 문자의 한가운데가 되어 글이 깨진다.
    // 문자의 시작으로 되돌려야 한다.
    REQUIRE(luil::win32::utf8_from_acp(text, 2) == 1u);
    REQUIRE(luil::win32::utf8_from_acp(text, 3) == 5u);
}

TEST_CASE("ACP conversions clamp instead of running off the end", "[win32][tsf]")
{
    constexpr std::u8string_view text { u8"ab" };
    REQUIRE(luil::win32::acp_from_utf8(text, 99) == 2);
    REQUIRE(luil::win32::utf8_from_acp(text, 99) == 2u);
    REQUIRE(luil::win32::utf8_from_acp(text, -1) == 0u);
    REQUIRE(luil::win32::acp_length({}) == 0);
    REQUIRE(luil::win32::utf8_from_acp({}, 3) == 0u);
}

namespace {
    // TSF가 묻는 것에 고정된 답을 주는 최소 host다.
    // 실제 배선은 `application_window`가 한다.
    class stub_host final : public luil::win32::tsf_host
    {
    public:
        [[nodiscard]] std::optional<luil::text_input_target> focused_text_target() const override
        {
            return focused;
        }

        [[nodiscard]] luil::win32::shadow_document committed_document() const override
        {
            ++document_reads;
            return document;
        }

        [[nodiscard]] std::optional<RECT> text_screen_rect(const luil::win32::shadow_document&, std::size_t, std::size_t) const override
        {
            if (fail)
                fail();
            return RECT { 0, 0, 100, 20 };
        }

        void post_composition(luil::text_composition_event intent) override
        {
            if (intent.composing == false && on_clear)
                on_clear();
            compositions.push_back(std::move(intent));
        }

        void post_edit(luil::text_edit_request intent) override
        {
            if (fail)
                fail();
            edits.push_back(std::move(intent));
        }

        // 있으면 편집을 받을 때와 자리를 답할 때 부른다. 던지는 host를 흉내 낸다.
        std::function<void()> fail {};

        std::function<void()> on_clear {};
        mutable std::size_t document_reads { 0 };
        std::optional<luil::text_input_target> focused {};
        luil::win32::shadow_document document {};
        std::vector<luil::text_composition_event> compositions {};
        std::vector<luil::text_edit_request> edits {};
    };

    // COM STA를 이 test 동안만 잡는다.
    // 앱에서는 `main.cpp`가 잡는다.
    class com_scope
    {
    public:
        com_scope() noexcept
            : result_ { CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED) }
        {
        }

        com_scope(const com_scope&) = delete;
        com_scope(com_scope&&) = delete;
        com_scope& operator=(const com_scope&) = delete;
        com_scope& operator=(com_scope&&) = delete;

        ~com_scope()
        {
            if (SUCCEEDED(result_))
                CoUninitialize();
        }

        [[nodiscard]] bool ready() const noexcept
        {
            return SUCCEEDED(result_);
        }

    private:
        HRESULT result_ { S_OK };
    };

    // 띄우지 않는 창이다. 보이지도 활성화되지도 않아 사용자의 초점을 건드리지 않는다.
    class hidden_window
    {
    public:
        hidden_window() noexcept
            : window_ { CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 10, 10, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr) }
        {
        }

        hidden_window(const hidden_window&) = delete;
        hidden_window(hidden_window&&) = delete;
        hidden_window& operator=(const hidden_window&) = delete;
        hidden_window& operator=(hidden_window&&) = delete;

        ~hidden_window()
        {
            if (window_ != nullptr)
                DestroyWindow(window_);
        }

        [[nodiscard]] HWND get() const noexcept
        {
            return window_;
        }

    private:
        HWND window_ { nullptr };
    };

    [[nodiscard]] bool has_ime_context(const HWND window) noexcept
    {
        const HIMC context { ImmGetContext(window) };
        if (context != nullptr)
            ImmReleaseContext(window, context);
        return context != nullptr;
    }

    // sink 계약 검증용 최소 sink다. 어떤 알림이 왔는지만 센다.
    // test scope 밖으로 참조가 남지 않으므로 스스로 지우지 않는다.
    class counting_sink final : public ITextStoreACPSink
    {
    public:
        HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override
        {
            if (ppv == nullptr)
                return E_INVALIDARG;
            *ppv = nullptr;
            if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_ITextStoreACPSink))
                *ppv = static_cast<ITextStoreACPSink*>(this);
            else
                return E_NOINTERFACE;
            AddRef();
            return S_OK;
        }

        ULONG STDMETHODCALLTYPE AddRef() override
        {
            return ++references;
        }

        ULONG STDMETHODCALLTYPE Release() override
        {
            return --references;
        }

        HRESULT STDMETHODCALLTYPE OnTextChange(DWORD, const TS_TEXTCHANGE*) override
        {
            ++text_changes;
            return S_OK;
        }

        HRESULT STDMETHODCALLTYPE OnSelectionChange() override
        {
            ++selection_changes;
            return S_OK;
        }

        HRESULT STDMETHODCALLTYPE OnLayoutChange(TsLayoutCode, TsViewCookie) override
        {
            ++layout_changes;
            return S_OK;
        }

        HRESULT STDMETHODCALLTYPE OnStatusChange(DWORD) override
        {
            return S_OK;
        }

        HRESULT STDMETHODCALLTYPE OnAttrsChange(LONG, LONG, ULONG, const TS_ATTRID*) override
        {
            return S_OK;
        }

        HRESULT STDMETHODCALLTYPE OnLockGranted(DWORD) override
        {
            return on_lock ? on_lock() : S_OK;
        }

        HRESULT STDMETHODCALLTYPE OnStartEditTransaction() override
        {
            return S_OK;
        }

        HRESULT STDMETHODCALLTYPE OnEndEditTransaction() override
        {
            return S_OK;
        }

        ULONG references { 0 };
        std::function<HRESULT()> on_lock {};
        int text_changes { 0 };
        int selection_changes { 0 };
        int layout_changes { 0 };
    };

    // text store의 COM 참조를 test 동안만 잡는다.
    struct store_release
    {
        void operator()(ITextStoreACP2* const store) const noexcept
        {
            if (store != nullptr)
                store->Release();
        }
    };
    using store_pointer = std::unique_ptr<ITextStoreACP2, store_release>;

    struct com_release
    {
        void operator()(IUnknown* const object) const noexcept
        {
            if (object != nullptr)
                object->Release();
        }
    };
    template<typename interface_type>
    using com_pointer = std::unique_ptr<interface_type, com_release>;

    template<typename interface_type>
    [[nodiscard]] com_pointer<interface_type> query(IUnknown& object, const IID& id)
    {
        void* found { nullptr };
        return SUCCEEDED(object.QueryInterface(id, &found)) ? com_pointer<interface_type> { static_cast<interface_type*>(found) } : nullptr;
    }

    // 입력기 노릇을 한다. session의 문맥에 실제 TSF 조합을 세우므로, 조합을 끝내는 일도 TSF manager를 거친다.
    // test scope 밖으로 참조가 남지 않으므로 스스로 지우지 않는다.
    class fake_tip final
        : public ITfEditSession
        , public ITfCompositionSink
    {
    public:
        fake_tip()
        {
            void* found { nullptr };
            if (FAILED(CoCreateInstance(CLSID_TF_ThreadMgr, nullptr, CLSCTX_INPROC_SERVER, IID_ITfThreadMgr, &found)))
                return;
            manager_.reset(static_cast<ITfThreadMgr*>(found));
            active_ = SUCCEEDED(manager_->Activate(&client_));
        }

        fake_tip(const fake_tip&) = delete;
        fake_tip(fake_tip&&) = delete;
        fake_tip& operator=(const fake_tip&) = delete;
        fake_tip& operator=(fake_tip&&) = delete;

        ~fake_tip()
        {
            composition_.reset();
            if (active_)
                static_cast<void>(manager_->Deactivate());
        }

        // 조합 글을 바꾼다. 조합이 없으면 선택 자리에서 시작한다.
        [[nodiscard]] bool compose(const std::wstring_view text)
        {
            return edit([this, text](ITfContext& context, const TfEditCookie cookie) {
                if (composition_ == nullptr && start(context, cookie) == false)
                    return false;
                return write(context, cookie, text);
            });
        }

        // 앞 조합을 확정하고 다음 조합을 한 편집 session에 잇는다. 한글 입력기가 음절을 넘길 때의 차례다.
        [[nodiscard]] bool commit_then_compose(const std::wstring_view text)
        {
            return edit([this, text](ITfContext& context, const TfEditCookie cookie) {
                if (composition_ == nullptr || FAILED(composition_->EndComposition(cookie)))
                    return false;
                composition_.reset();
                return start(context, cookie) && write(context, cookie, text);
            });
        }

        // 조합 없이 글을 넣는다. 필기나 음성 입력기의 차례다.
        [[nodiscard]] bool insert(const std::wstring_view text)
        {
            return edit([text](ITfContext& context, const TfEditCookie cookie) { return insert_text(context, cookie, text); });
        }

        // 위의 일을 TSF가 나중에 메시지 루프에서 부르게 한다. 부른 뒤에는 메시지를 돌려야 한다.
        [[nodiscard]] bool insert_later(const std::wstring_view text)
        {
            later_ = focused_context();
            if (later_ == nullptr)
                return false;
            context_ = later_.get();
            work_ = [this, text](ITfContext& context, const TfEditCookie cookie) {
                granted_later = true;
                return insert_text(context, cookie, text);
            };
            HRESULT result { E_FAIL };
            return SUCCEEDED(later_->RequestEditSession(client_, this, TF_ES_ASYNC | TF_ES_READWRITE, &result)) && SUCCEEDED(result);
        }
        bool granted_later { false };

        // 이미 있는 글 [begin, end)를 다시 조합한다 (한자 변환).
        [[nodiscard]] bool reconvert(const LONG begin, const LONG end, const std::wstring_view text)
        {
            return edit([this, begin, end, text](ITfContext& context, const TfEditCookie cookie) {
                ITfRange* place { nullptr };
                if (FAILED(context.GetStart(cookie, &place)) || place == nullptr)
                    return false;
                const com_pointer<ITfRange> range { place };
                LONG moved { 0 };
                if (FAILED(range->ShiftEnd(cookie, end, &moved, nullptr)) || FAILED(range->ShiftStart(cookie, begin, &moved, nullptr)))
                    return false;
                const auto compositions { query<ITfContextComposition>(context, IID_ITfContextComposition) };
                ITfComposition* started { nullptr };
                if (compositions == nullptr || FAILED(compositions->StartComposition(cookie, range.get(), this, &started)) || started == nullptr)
                    return false;
                composition_.reset(started);
                return write(context, cookie, text);
            });
        }

        // 글 [begin, end)가 화면에서 차지하는 자리를 묻는다. 후보 창을 놓는 입력기의 차례다.
        [[nodiscard]] std::optional<RECT> extent(const LONG begin, const LONG end)
        {
            RECT result {};
            const bool answered {
                edit([begin, end, &result](ITfContext& context, const TfEditCookie cookie) {
                    ITfRange* place { nullptr };
                    if (FAILED(context.GetStart(cookie, &place)) || place == nullptr)
                        return false;
                    const com_pointer<ITfRange> range { place };
                    LONG moved { 0 };
                    if (FAILED(range->ShiftEnd(cookie, end, &moved, nullptr)) || FAILED(range->ShiftStart(cookie, begin, &moved, nullptr)))
                        return false;
                    ITfContextView* active { nullptr };
                    if (FAILED(context.GetActiveView(&active)) || active == nullptr)
                        return false;
                    const com_pointer<ITfContextView> view { active };
                    BOOL clipped { FALSE };
                    return SUCCEEDED(view->GetTextExt(cookie, range.get(), &result, &clipped));
                }),
            };
            return answered ? std::optional { result } : std::nullopt;
        }

        [[nodiscard]] bool composing() const noexcept
        {
            return composition_ != nullptr;
        }

        [[nodiscard]] bool commit()
        {
            return edit([this](ITfContext&, const TfEditCookie cookie) {
                const bool ended { composition_ != nullptr && SUCCEEDED(composition_->EndComposition(cookie)) };
                composition_.reset();
                return ended;
            });
        }

        HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override
        {
            if (ppv == nullptr)
                return E_INVALIDARG;
            *ppv = nullptr;
            if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_ITfEditSession))
                *ppv = static_cast<ITfEditSession*>(this);
            else if (IsEqualIID(riid, IID_ITfCompositionSink))
                *ppv = static_cast<ITfCompositionSink*>(this);
            else
                return E_NOINTERFACE;
            AddRef();
            return S_OK;
        }

        ULONG STDMETHODCALLTYPE AddRef() override
        {
            return ++references_;
        }

        ULONG STDMETHODCALLTYPE Release() override
        {
            return --references_;
        }

        HRESULT STDMETHODCALLTYPE DoEditSession(const TfEditCookie cookie) override
        {
            return work_ && context_ != nullptr && work_(*context_, cookie) ? S_OK : E_FAIL;
        }

        // 앱 쪽이 조합을 끝냈다.
        HRESULT STDMETHODCALLTYPE OnCompositionTerminated(TfEditCookie, ITfComposition*) override
        {
            ++terminated;
            composition_.reset();
            return S_OK;
        }

        int terminated { 0 };

    private:
        [[nodiscard]] static bool insert_text(ITfContext& context, const TfEditCookie cookie, const std::wstring_view text)
        {
            const auto insertion { query<ITfInsertAtSelection>(context, IID_ITfInsertAtSelection) };
            ITfRange* place { nullptr };
            if (insertion == nullptr || FAILED(insertion->InsertTextAtSelection(cookie, 0, text.data(), static_cast<LONG>(text.size()), &place)))
                return false;
            const com_pointer<ITfRange> range { place };
            return true;
        }

        // 초점을 가진 문서의 맨 위 문맥이다.
        [[nodiscard]] com_pointer<ITfContext> focused_context() const
        {
            if (active_ == false)
                return nullptr;
            ITfDocumentMgr* document { nullptr };
            if (FAILED(manager_->GetFocus(&document)) || document == nullptr)
                return nullptr;
            const com_pointer<ITfDocumentMgr> focused { document };
            ITfContext* top { nullptr };
            return SUCCEEDED(focused->GetTop(&top)) ? com_pointer<ITfContext> { top } : nullptr;
        }

        [[nodiscard]] bool edit(std::function<bool(ITfContext&, TfEditCookie)> work)
        {
            const com_pointer<ITfContext> context { focused_context() };
            if (context == nullptr)
                return false;

            context_ = context.get();
            work_ = std::move(work);
            HRESULT result { E_FAIL };
            const HRESULT requested { context->RequestEditSession(client_, this, TF_ES_SYNC | TF_ES_READWRITE, &result) };
            work_ = {};
            context_ = nullptr;
            return SUCCEEDED(requested) && result == S_OK;
        }

        [[nodiscard]] bool start(ITfContext& context, const TfEditCookie cookie)
        {
            const auto insertion { query<ITfInsertAtSelection>(context, IID_ITfInsertAtSelection) };
            const auto compositions { query<ITfContextComposition>(context, IID_ITfContextComposition) };
            if (insertion == nullptr || compositions == nullptr)
                return false;
            ITfRange* place { nullptr };
            if (FAILED(insertion->InsertTextAtSelection(cookie, TF_IAS_QUERYONLY, nullptr, 0, &place)) || place == nullptr)
                return false;
            const com_pointer<ITfRange> range { place };
            ITfComposition* started { nullptr };
            if (FAILED(compositions->StartComposition(cookie, range.get(), this, &started)) || started == nullptr)
                return false;
            composition_.reset(started);
            return true;
        }

        [[nodiscard]] bool write(ITfContext& context, const TfEditCookie cookie, const std::wstring_view text)
        {
            ITfRange* whole { nullptr };
            if (FAILED(composition_->GetRange(&whole)) || whole == nullptr)
                return false;
            const com_pointer<ITfRange> range { whole };
            if (FAILED(range->SetText(cookie, 0, text.data(), static_cast<LONG>(text.size()))) || FAILED(range->Collapse(cookie, TF_ANCHOR_END)))
                return false;
            TF_SELECTION caret { range.get(), { TF_AE_END, FALSE } };
            return SUCCEEDED(context.SetSelection(cookie, 1, &caret));
        }

        com_pointer<ITfThreadMgr> manager_ {};
        com_pointer<ITfComposition> composition_ {};
        com_pointer<ITfContext> later_ {};
        std::function<bool(ITfContext&, TfEditCookie)> work_ {};
        ITfContext* context_ { nullptr };
        TfClientId client_ { 0 };
        ULONG references_ { 1 };
        bool active_ { false };
    };

    // logic 노릇을 한다. 편집은 `host.edits`에 온 차례로 쌓이고 시험이 시킬 때만 처리한다.
    class slow_app
    {
    public:
        slow_app(stub_host& host, luil::win32::tsf_input_session& session) noexcept
            : host_ { &host }
            , session_ { &session }
        {
        }

        // 밀린 편집을 앞에서부터 처리한다.
        void handle(const std::size_t count = std::numeric_limits<std::size_t>::max())
        {
            for (std::size_t done { 0 }; done < count && handled_ < host_->edits.size(); ++done)
                luil::apply_text_edit(draft, host_->edits[handled_++], filter);
        }

        // 입력기가 먹지 않은 키의 글자다. 창은 글자를 controller로 보내고 session에 알린다. controller는 번호 없는 편집을 낸다.
        void type(const char32_t character)
        {
            luil::text_edit_request request {};
            request.target = luil::text_input_target { 1 };
            if (character == U'\b')
                request.command = luil::text::text_edit_command::backspace;
            else
                request.text = luil::text::text_edit_encode_utf8(character);
            host_->edits.push_back(std::move(request));
            session_->note_typed_character(character);
        }

        // 지금 초안을 실은 tree로 frame을 그린다. `later`는 앞 frame에서 지난 시간이다.
        void frame(const std::chrono::steady_clock::duration later = {})
        {
            elapsed_ += later;
            const auto view { luil::make_text_input_view(draft, std::nullopt, luil::text_input_target { 1 }) };
            host_->document = { view.text, view.caret, view.anchor, view.applied_sequence };
            session_->synchronize(std::chrono::steady_clock::now() + elapsed_);
        }

        luil::text::text_edit_state draft {};
        luil::text_insert_filter filter {};

    private:
        stub_host* host_ { nullptr };
        luil::win32::tsf_input_session* session_ { nullptr };
        std::size_t handled_ { 0 };
        std::chrono::steady_clock::duration elapsed_ {};
    };

    // caret 깜빡임이 부르는 frame의 간격이다. 처리 번호를 기다리는 한도보다 길다.
    constexpr std::chrono::milliseconds stalled_frame { luil::win32::tsf_input_session::acknowledge_wait + std::chrono::milliseconds { 30 } };
}

// TSF 연결이 실제로 서는지다.
// ITfThreadMgr2 활성화 · document manager · context · text
// store 한 벌이 모두 성립해야 조합이 박스 안에서 이루어진다.
TEST_CASE("A TSF session activates and tears down cleanly", "[win32][tsf]")
{
    const com_scope com {};
    if (com.ready() == false)
        SKIP("COM apartment initialization failed.");

    stub_host host {};
    const std::unique_ptr<luil::win32::tsf_input_session> session {
        luil::win32::tsf_input_session::create(nullptr, host),
    };
    if (session == nullptr)
        SKIP("Text Services Framework is not available on this machine.");

    REQUIRE(session->composing() == false);

    // 초점이 없으면 아무 일도 하지 않는다.
    session->synchronize();
    REQUIRE(host.compositions.empty());
    REQUIRE(host.edits.empty());

    // 초점이 들어오면 그림자를 채우고 TIP에 문서를 넘긴다.
    // 조합이 없으므로 logic으로 나가는 것은 아직 없다.
    host.focused = luil::text_input_target { 1 };
    host.document = { u8"main", 4u, 4u };
    session->synchronize();
    REQUIRE(session->composing() == false);
    REQUIRE(session->owns_tsf_focus());
    REQUIRE(host.edits.empty());

    SECTION("A stable target reads its document once per synchronization")
    {
        for (const bool read_only : { false, true })
        {
            CAPTURE(read_only);
            host.document.read_only = read_only;
            session->synchronize();
            host.document_reads = 0;
            for (int index { 0 }; index < 3; ++index)
                session->synchronize();
            CHECK(host.document_reads == 3u);
        }
        session->set_window_focused(false);
        host.document_reads = 0;
        session->synchronize();
        CHECK(host.document_reads == 0u);
    }

    SECTION("Ending a composition during a focus change reads the new target and document again")
    {
        luil::win32::start_session_composition_for_test(*session);
        REQUIRE(session->composing());
        host.focused = luil::text_input_target { 2 };
        host.document = { u8"before", 6u, 6u };

        SECTION("The callback redirects focus")
        {
            host.on_clear = [&] {
                host.focused = luil::text_input_target { 3 };
                host.document = { u8"after", 5u, 5u };
            };
            session->synchronize();
            REQUIRE(host.edits.size() == 1u);
            REQUIRE(host.edits.front().target == luil::text_input_target { 1 });
            host.on_clear = {};
            luil::win32::start_session_composition_for_test(*session);
            session->commit_composition();
            REQUIRE(host.edits.size() == 2u);
            CHECK(host.edits.back().target == luil::text_input_target { 3 });
            CHECK(host.edits.back().text == u8"after");
        }
        SECTION("The new field becomes a password box")
        {
            host.on_clear = [&] { host.document.secret = true; };
            session->synchronize();
            REQUIRE_FALSE(session->owns_tsf_focus());
            REQUIRE_FALSE(session->composing());
        }
    }

    SECTION("Window focus loss detaches and does not restore a cleared logical target")
    {
        // HWND focus 상실은 session target과 TSF focus를 즉시 떼고, 뒤따르는
        // surface focus event가 app의 논리 text focus도 거둔다.
        session->set_window_focused(false);
        REQUIRE(session->owns_tsf_focus() == false);

        host.focused.reset();
        session->set_window_focused(true);
        REQUIRE(session->owns_tsf_focus() == false);
        REQUIRE(session->composing() == false);
        REQUIRE(host.edits.empty());
        REQUIRE(host.compositions.empty());
    }

    SECTION("A password box takes no document so the IME does not compose into it")
    {
        // 암호 칸은 TIP에 넘기지 않는다. 초점이 없을 때처럼 빈 document가 초점을 받는다.
        host.focused = luil::text_input_target { 2 };
        host.document = { u8"", 0u, 0u };
        host.document.secret = true;
        session->synchronize();
        REQUIRE(session->owns_tsf_focus() == false);

        // 일반 칸으로 돌아오면 다시 문서를 넘긴다.
        host.focused = luil::text_input_target { 1 };
        host.document = { u8"main", 4u, 4u };
        session->synchronize();
        REQUIRE(session->owns_tsf_focus());
    }
}

// 표면은 포인터 누름을 넘기기 전에 조합을 확정한다. 확정 글과 표시 해제가 그 호출 안에서
// 한 번씩만 나가야 누름이 낸 caret 이동이 확정 글 뒤에 앱에 닿는다.
TEST_CASE("Committing a TSF composition posts the committed text once before returning", "[win32][tsf]")
{
    const com_scope com {};
    if (com.ready() == false)
        SKIP("COM apartment initialization failed.");

    stub_host host {};
    const std::unique_ptr<luil::win32::tsf_input_session> session {
        luil::win32::tsf_input_session::create(nullptr, host),
    };
    if (session == nullptr)
        SKIP("Text Services Framework is not available on this machine.");

    host.focused = luil::text_input_target { 1 };
    host.document = { u8"확정", 6u, 6u };
    session->synchronize();
    REQUIRE(host.edits.empty());

    // 조합이 없으면 아무것도 보내지 않는다.
    session->commit_composition();
    REQUIRE(host.edits.empty());
    REQUIRE(host.compositions.empty());

    luil::win32::start_session_composition_for_test(*session);
    REQUIRE(session->composing());

    session->commit_composition();
    REQUIRE(session->composing() == false);
    REQUIRE(host.edits.size() == 1u);
    REQUIRE(host.edits[0].target == luil::text_input_target { 1 });
    REQUIRE(host.edits[0].command == luil::text::text_edit_command::replace_all);
    REQUIRE(host.edits[0].text == u8"확정");
    REQUIRE(host.edits[0].offset == 6u);
    // 마지막 조합 알림은 표시 해제다.
    REQUIRE(host.compositions.empty() == false);
    REQUIRE(host.compositions.back().composing == false);

    // 두 번 확정해도 같은 글을 다시 보내지 않는다.
    const std::size_t compositions { host.compositions.size() };
    session->commit_composition();
    REQUIRE(host.edits.size() == 1u);
    REQUIRE(host.compositions.size() == compositions);
}

TEST_CASE("App text that changes during a TSF composition wins and nothing is committed", "[win32][tsf]")
{
    const com_scope com {};
    if (com.ready() == false)
        SKIP("COM apartment initialization failed.");

    stub_host host {};
    const std::unique_ptr<luil::win32::tsf_input_session> session {
        luil::win32::tsf_input_session::create(nullptr, host),
    };
    if (session == nullptr)
        SKIP("Text Services Framework is not available on this machine.");
    host.focused = luil::text_input_target { 1 };
    host.document = { u8"ab", 2u, 2u };
    session->synchronize();

    fake_tip tip {};
    REQUIRE(tip.compose(L"하"));
    REQUIRE(session->composing());
    REQUIRE(host.compositions.back().text == u8"ab하");
    REQUIRE(host.edits.empty());

    // 글이 그대로면 caret이 움직여도 조합을 이어 간다.
    host.document = { u8"ab", 0u, 0u };
    session->synchronize();
    REQUIRE(session->composing());
    REQUIRE(tip.terminated == 0);

    // 앱이 글을 바꿨다. 조합 글을 확정하지 않고 끝낸다.
    host.document = { u8"앱", 3u, 3u };
    session->synchronize();
    REQUIRE(session->composing() == false);
    REQUIRE(tip.terminated == 1);
    REQUIRE(host.edits.empty());
    REQUIRE(host.compositions.back().target == luil::text_input_target { 1 });
    REQUIRE(host.compositions.back().composing == false);

    // 버린 조합을 뒤늦게 확정하지 않고, 조합 표시도 다시 거두지 않는다.
    const std::size_t compositions { host.compositions.size() };
    session->commit_composition();
    session->synchronize();
    REQUIRE(host.edits.empty());
    REQUIRE(host.compositions.size() == compositions);

    // 이어서 친 글은 앱의 글 위에 선다.
    REQUIRE(tip.compose(L"글"));
    REQUIRE(host.compositions.back().text == u8"앱글");
    REQUIRE(tip.commit());
    REQUIRE(host.edits.size() == 1u);
    REQUIRE(host.edits[0].text == u8"앱글");
    REQUIRE(host.edits[0].base != nullptr);
    REQUIRE(*host.edits[0].base == u8"앱");
    CHECK(host.edits[0].replacement == luil::text::text_change { 3, 0, 3 });
}

// 확정 글은 logic을 거쳐 늦게 돌아온다. 그 메아리를 앱이 바꾼 글로 읽으면 이어 치는 음절이 사라진다.
TEST_CASE("A TSF composition survives the echo of the syllable committed before it", "[win32][tsf]")
{
    const com_scope com {};
    if (com.ready() == false)
        SKIP("COM apartment initialization failed.");

    constexpr luil::text_input_target note { 1 };
    stub_host host {};
    const std::unique_ptr<luil::win32::tsf_input_session> session {
        luil::win32::tsf_input_session::create(nullptr, host),
    };
    if (session == nullptr)
        SKIP("Text Services Framework is not available on this machine.");
    host.focused = note;
    session->synchronize();
    luil::text::text_edit_state draft {};
    bool numbered { true };
    const auto publish = [&](const std::chrono::steady_clock::duration later = {}) {
        const auto view { luil::make_text_input_view(draft, std::nullopt, note) };
        host.document = { view.text, view.caret, view.anchor, numbered ? view.applied_sequence : std::uint64_t { 0 } };
        session->synchronize(std::chrono::steady_clock::now() + later);
    };

    fake_tip tip {};
    REQUIRE(tip.compose(L"가"));
    REQUIRE(tip.commit_then_compose(L"나"));
    REQUIRE(host.edits.size() == 1u);
    REQUIRE(host.edits[0].text == u8"가");
    REQUIRE(host.edits[0].sequence != 0u);
    REQUIRE(host.compositions.back().text == u8"가나");

    // 앱은 아직 옛 글이다.
    publish();
    REQUIRE(session->composing());

    SECTION("Both syllables land when the app catches up between them")
    {
        luil::apply_text_edit(draft, host.edits[0]);
        publish();
        REQUIRE(session->composing());
        REQUIRE(tip.commit());
        REQUIRE(host.edits.size() == 2u);
        luil::apply_text_edit(draft, host.edits[1]);
        REQUIRE(draft.text == u8"가나");
    }

    SECTION("Both syllables land when the app handles them together")
    {
        REQUIRE(tip.commit());
        REQUIRE(host.edits.size() == 2u);
        REQUIRE(*host.edits[1].base == u8"가");
        for (const luil::text_edit_request& edit : host.edits)
            luil::apply_text_edit(draft, edit);
        REQUIRE(draft.text == u8"가나");
    }

    SECTION("A view without edit numbers is matched by its text")
    {
        numbered = false;
        luil::apply_text_edit(draft, host.edits[0]);
        publish();
        REQUIRE(session->composing());
        // 그 뒤의 변경은 기다리지 않고 곧바로 본다.
        luil::text::text_edit_set_text(draft, u8"앱", true);
        publish();
        REQUIRE(session->composing() == false);
        REQUIRE(host.edits.size() == 1u);
    }

    SECTION("An app that drops the edit is believed after the wait")
    {
        publish(luil::win32::tsf_input_session::acknowledge_wait + std::chrono::seconds { 1 });
        REQUIRE(session->composing() == false);
        REQUIRE(host.edits.size() == 1u);
        REQUIRE(tip.compose(L"다"));
        REQUIRE(host.compositions.back().text == u8"다");
    }

    SECTION("App text set before the syllable arrives is kept and ends the composition")
    {
        luil::text::text_edit_set_text(draft, u8"앱", true);
        publish();
        REQUIRE(session->composing());
        luil::apply_text_edit(draft, host.edits[0]);
        REQUIRE(draft.text == u8"앱");
        publish();
        REQUIRE(session->composing() == false);
        REQUIRE(tip.terminated == 1);
        REQUIRE(host.edits.size() == 1u);
    }

    SECTION("A change the session has not seen yet survives the commit")
    {
        luil::apply_text_edit(draft, host.edits[0]);
        publish();
        luil::text::text_edit_set_text(draft, u8"", true);
        REQUIRE(tip.commit());
        luil::apply_text_edit(draft, host.edits[1]);
        REQUIRE(draft.text.empty());
        publish();
        REQUIRE(tip.compose(L"다"));
        REQUIRE(host.compositions.back().text == u8"다");
    }
}

// logic이 오래 멈춰도 앱의 글은 옛것 그대로일 뿐이다. 그것을 앱이 바꾼 글로 읽으면 이어 친 음절이 모두 사라진다.
TEST_CASE("Syllables typed while the app stalls past the wait all land", "[win32][tsf]")
{
    const com_scope com {};
    if (com.ready() == false)
        SKIP("COM apartment initialization failed.");

    stub_host host {};
    const std::unique_ptr<luil::win32::tsf_input_session> session {
        luil::win32::tsf_input_session::create(nullptr, host),
    };
    if (session == nullptr)
        SKIP("Text Services Framework is not available on this machine.");
    host.focused = luil::text_input_target { 1 };
    session->synchronize();
    slow_app app { host, *session };
    fake_tip tip {};
    REQUIRE(tip.compose(L"하"));
    REQUIRE(tip.commit());
    app.handle();
    app.frame();

    REQUIRE(tip.compose(L"가"));
    REQUIRE(tip.commit_then_compose(L"나"));
    app.frame(stalled_frame);
    app.frame(stalled_frame);
    REQUIRE(session->composing());
    REQUIRE(tip.terminated == 0);
    REQUIRE(host.compositions.back().text == u8"하가나");

    SECTION("The app handles the backlog at once")
    {
        REQUIRE(tip.commit_then_compose(L"다"));
        app.frame(stalled_frame);
        REQUIRE(tip.commit_then_compose(L"라"));
        app.handle();
        app.frame(stalled_frame);
        REQUIRE(session->composing());
        REQUIRE(tip.commit());
        app.handle();
        app.frame();
        REQUIRE(app.draft.text == u8"하가나다라");
        REQUIRE(tip.terminated == 0);
    }

    SECTION("The app handles the backlog one edit at a time with stalls in between")
    {
        REQUIRE(tip.commit_then_compose(L"다"));
        REQUIRE(tip.commit_then_compose(L"라"));
        for (int step { 0 }; step < 3; ++step)
        {
            app.handle(1);
            app.frame(stalled_frame);
            app.frame(stalled_frame);
            REQUIRE(session->composing());
        }
        REQUIRE(tip.commit());
        app.frame(stalled_frame);
        app.handle();
        app.frame();
        REQUIRE(app.draft.text == u8"하가나다라");
        REQUIRE(tip.terminated == 0);
    }

    SECTION("A finished composition also waits for the app")
    {
        REQUIRE(tip.commit());
        app.frame(stalled_frame);
        REQUIRE(tip.compose(L"다"));
        REQUIRE(host.compositions.back().text == u8"하가나다");
        app.handle();
        app.frame(stalled_frame);
        REQUIRE(tip.commit());
        app.handle();
        REQUIRE(app.draft.text == u8"하가나다");
    }

    SECTION("Text the app sets during the stall still wins")
    {
        luil::text::text_edit_set_text(app.draft, u8"앱", true);
        app.frame(stalled_frame);
        REQUIRE(session->composing() == false);
        REQUIRE(tip.terminated == 1);
        app.handle();
        app.frame();
        REQUIRE(app.draft.text == u8"앱");
        REQUIRE(tip.compose(L"다"));
        REQUIRE(host.compositions.back().text == u8"앱다");
    }

    // 앱이 편집을 끝내 처리하지 않아도 초점이 떠나면 옛 그림자를 놓는다.
    SECTION("Moving the focus lets go of an edit the app never handles")
    {
        host.focused = luil::text_input_target { 2 };
        host.document = { u8"새", 3u, 3u };
        session->synchronize();
        REQUIRE(session->composing() == false);
        REQUIRE(tip.compose(L"칸"));
        REQUIRE(host.compositions.back().target == luil::text_input_target { 2 });
        REQUIRE(host.compositions.back().text == u8"새칸");
        REQUIRE(tip.commit());

        host.focused = luil::text_input_target { 1 };
        app.frame();
        REQUIRE(tip.compose(L"다"));
        REQUIRE(host.compositions.back().text == u8"하다");
    }

    SECTION("Losing the field lets go of an edit the app never handles")
    {
        host.focused.reset();
        session->synchronize();
        REQUIRE(session->composing() == false);
        host.focused = luil::text_input_target { 1 };
        app.frame();
        REQUIRE(tip.compose(L"다"));
        REQUIRE(host.compositions.back().text == u8"하다");
    }
}

// 조합을 끝낸 Space는 입력기가 아니라 창의 글자 경로로 간다. 앱이 늦으면 다음 음절이 그 글자보다 먼저 시작한다.
TEST_CASE("Spaces typed between syllables land in order while the app is behind", "[win32][tsf]")
{
    const com_scope com {};
    if (com.ready() == false)
        SKIP("COM apartment initialization failed.");

    stub_host host {};
    const std::unique_ptr<luil::win32::tsf_input_session> session {
        luil::win32::tsf_input_session::create(nullptr, host),
    };
    if (session == nullptr)
        SKIP("Text Services Framework is not available on this machine.");
    host.focused = luil::text_input_target { 1 };
    session->synchronize();
    slow_app app { host, *session };
    fake_tip tip {};

    // 처음 치는 칸이면 앱이 번호를 돌려준 적이 없다.
    SECTION("The first text of a session")
    {
        REQUIRE(tip.compose(L"가"));
        REQUIRE(tip.commit());
        app.type(U' ');
        app.frame(std::chrono::milliseconds { 100 });
        REQUIRE(tip.compose(L"나"));
        REQUIRE(host.compositions.back().text == u8"가 나");
        app.frame(std::chrono::milliseconds { 100 });
        REQUIRE(tip.commit());
        app.type(U' ');
        app.frame(std::chrono::milliseconds { 100 });
        REQUIRE(tip.compose(L"다"));
        for (int step { 0 }; step < 4; ++step)
        {
            app.handle(1);
            app.frame(std::chrono::milliseconds { 200 });
            REQUIRE(session->composing());
        }
        REQUIRE(tip.commit());
        app.handle();
        app.frame();
        REQUIRE(app.draft.text == u8"가 나 다");
        REQUIRE(tip.terminated == 0);
    }

    SECTION("An app that has answered before")
    {
        REQUIRE(tip.compose(L"하"));
        REQUIRE(tip.commit());
        app.handle();
        app.frame();

        REQUIRE(tip.compose(L"가"));
        REQUIRE(tip.commit());
        app.type(U' ');
        app.frame(stalled_frame);

        SECTION("The backlog is handled at once")
        {
            REQUIRE(tip.compose(L"나"));
            app.frame(stalled_frame);
            REQUIRE(tip.commit());
            app.type(U' ');
            app.frame(stalled_frame);
            REQUIRE(tip.compose(L"다"));
            REQUIRE(host.compositions.back().text == u8"하가 나 다");
            app.handle();
            app.frame(stalled_frame);
            REQUIRE(session->composing());
        }

        SECTION("The space comes back after the syllable before it")
        {
            app.handle(1);
            app.frame(std::chrono::milliseconds { 300 });
            REQUIRE(tip.compose(L"나"));
            app.frame(stalled_frame);
            REQUIRE(session->composing());
            app.handle(1);
            app.frame();
            REQUIRE(session->composing());
            REQUIRE(tip.commit());
            app.type(U' ');
            REQUIRE(tip.compose(L"다"));
            app.handle(1);
            app.frame(stalled_frame);
            REQUIRE(session->composing());
        }

        SECTION("A backspace takes the space back")
        {
            app.type(U'\b');
            app.type(U' ');
            REQUIRE(tip.compose(L"나"));
            app.handle(3);
            app.frame(stalled_frame);
            REQUIRE(session->composing());
            REQUIRE(tip.commit());
            app.type(U' ');
            REQUIRE(tip.compose(L"다"));
        }

        REQUIRE(tip.commit());
        app.handle();
        app.frame();
        REQUIRE(app.draft.text == u8"하가 나 다");
        REQUIRE(tip.terminated == 0);
    }
}

// 글자 경로의 글자에는 답이 없다. 앱이 그 글자를 버려도 입력기가 없는 글자 위에 남지 않아야 한다.
TEST_CASE("A typed character the app does not take leaves the IME on the app text", "[win32][tsf]")
{
    const com_scope com {};
    if (com.ready() == false)
        SKIP("COM apartment initialization failed.");

    stub_host host {};
    const std::unique_ptr<luil::win32::tsf_input_session> session {
        luil::win32::tsf_input_session::create(nullptr, host),
    };
    if (session == nullptr)
        SKIP("Text Services Framework is not available on this machine.");
    host.focused = luil::text_input_target { 1 };
    session->synchronize();
    slow_app app { host, *session };
    app.filter = [](const std::u8string_view text) {
        std::u8string kept { text };
        std::erase(kept, u8' ');
        return kept;
    };
    fake_tip tip {};
    REQUIRE(tip.compose(L"가"));
    REQUIRE(tip.commit());
    app.type(U' ');

    SECTION("The app text is loaded before the next key when the app is quick")
    {
        app.handle();
        app.frame(std::chrono::milliseconds { 20 });
        app.frame(std::chrono::milliseconds { 80 });
        REQUIRE(tip.compose(L"나"));
        REQUIRE(host.compositions.back().text == u8"가나");
        app.frame(stalled_frame);
        REQUIRE(session->composing());
        REQUIRE(tip.commit());
    }

    SECTION("A composition that starts first still commits")
    {
        REQUIRE(tip.compose(L"나"));
        app.handle();
        app.frame(stalled_frame);
        app.frame(stalled_frame);
        REQUIRE(session->composing());
        REQUIRE(tip.commit());
    }

    app.handle();
    app.frame();
    REQUIRE(app.draft.text == u8"가나");
    REQUIRE(tip.compose(L"다"));
    REQUIRE(host.compositions.back().text == u8"가나다");
}

// 앱의 글로 돌아가기 전에 다음 음절을 시작하면 입력기의 글에는 앱이 버린 글자가 남아 있다. 그 위에 이어 친 음절도 남아야 한다.
TEST_CASE("Syllables typed right after a character the field drops all land", "[win32][tsf][dropped-character]")
{
    const com_scope com {};
    if (com.ready() == false)
        SKIP("COM apartment initialization failed.");

    stub_host host {};
    const std::unique_ptr<luil::win32::tsf_input_session> session {
        luil::win32::tsf_input_session::create(nullptr, host),
    };
    if (session == nullptr)
        SKIP("Text Services Framework is not available on this machine.");
    host.focused = luil::text_input_target { 1 };
    session->synchronize();
    slow_app app { host, *session };
    const bool inserted_only { GENERATE(false, true) };
    CAPTURE(inserted_only);
    if (inserted_only)
        app.filter = luil::text_selection_filter {
            .transform = [](const std::u8string_view text, const std::size_t caret, const std::size_t anchor) {
                luil::filtered_text kept {};
                for (std::size_t at { 0 }; at < text.size(); ++at)
                {
                    if (text[at] == u8' ')
                        continue;
                    kept.text.push_back(text[at]);
                    kept.caret += at < caret ? 1u : 0u;
                    kept.anchor += at < anchor ? 1u : 0u;
                }
                return kept;
            },
            .inserted_only = true,
        };
    else
        app.filter = [](const std::u8string_view text) {
            std::u8string kept { text };
            std::erase(kept, u8' ');
            return kept;
        };
    fake_tip tip {};
    REQUIRE(tip.compose(L"가"));
    REQUIRE(tip.commit());
    app.type(U' ');

    SECTION("One syllable")
    {
        REQUIRE(tip.compose(L"나"));
        app.handle();
        app.frame(stalled_frame);
        REQUIRE(session->composing());
        REQUIRE(tip.commit());
        app.handle();
        app.frame();
        CHECK(app.draft.text == u8"가나");
    }

    SECTION("A run of syllables with an app that keeps up")
    {
        REQUIRE(tip.compose(L"나"));
        app.handle();
        app.frame();
        REQUIRE(tip.commit_then_compose(L"다"));
        app.handle();
        app.frame();
        CHECK(session->composing());
        REQUIRE(tip.commit_then_compose(L"라"));
        app.handle();
        app.frame();
        CHECK(session->composing());
        REQUIRE(tip.commit());
        app.handle();
        app.frame();
        CHECK(app.draft.text == u8"가나다라");
    }

    SECTION("A run of syllables with an app that falls behind")
    {
        // 앱이 번호를 돌려준 적이 없어 답 없는 편집은 한도까지만 기다린다. 그 안에서 늦는다.
        REQUIRE(tip.compose(L"나"));
        app.frame(std::chrono::milliseconds { 100 });
        REQUIRE(tip.commit_then_compose(L"다"));
        app.frame(std::chrono::milliseconds { 100 });
        app.handle(1);
        app.frame();
        REQUIRE(session->composing());
        REQUIRE(tip.commit());
        app.handle();
        app.frame();
        CHECK(app.draft.text == u8"가나다");
    }

    SECTION("More dropped characters between the syllables")
    {
        app.type(U' ');
        REQUIRE(tip.compose(L"나"));
        app.handle(2);
        app.frame();
        REQUIRE(tip.commit());
        app.type(U' ');
        REQUIRE(tip.compose(L"다"));
        app.handle();
        app.frame();
        CHECK(session->composing());
        REQUIRE(tip.commit());
        app.handle();
        app.frame();
        CHECK(app.draft.text == u8"가나다");
    }

    // 버린 글자를 걷어 낸 뒤에는 입력기가 앱의 글 위에 선다.
    CHECK(tip.terminated == 0);
    REQUIRE(tip.compose(L"끝"));
    CHECK(host.compositions.back().text == app.draft.text + u8"끝");
}

// 앱이 받아들인 글자가 뒤에 사라지면 버린 것이 아니라 앱이 글을 바꾼 것이다.
TEST_CASE("App text that loses a character it had taken ends the composition", "[win32][tsf][dropped-character]")
{
    const com_scope com {};
    if (com.ready() == false)
        SKIP("COM apartment initialization failed.");

    stub_host host {};
    const std::unique_ptr<luil::win32::tsf_input_session> session {
        luil::win32::tsf_input_session::create(nullptr, host),
    };
    if (session == nullptr)
        SKIP("Text Services Framework is not available on this machine.");
    host.focused = luil::text_input_target { 1 };
    slow_app app { host, *session };
    fake_tip tip {};
    const auto replace = [&app](const std::u8string& text) { luil::text::text_edit_set_text(app.draft, text, true); };

    SECTION("a space the app had answered while later syllables were on the way")
    {
        replace(u8"가");
        app.frame();
        app.type(U' ');
        REQUIRE(tip.compose(L"나"));
        REQUIRE(tip.commit_then_compose(L"다"));
        REQUIRE(tip.commit_then_compose(L"라"));
        SECTION("answered by itself")
        {
            app.handle(1);
            app.frame();
            app.handle(1);
            app.frame();
        }
        SECTION("answered with the syllable after it")
        {
            app.handle(2);
            app.frame();
        }
        REQUIRE(session->composing());
        REQUIRE(app.draft.text == u8"가 나");
        app.handle();
        REQUIRE(app.draft.text == u8"가 나다");
        replace(u8"가나다");
        app.frame();
    }
    SECTION("letters of the app that equal the typed one")
    {
        replace(u8"a가a");
        app.frame();
        app.type(U'a');
        REQUIRE(tip.compose(L"나"));
        replace(u8"가");
        app.frame();
    }
    SECTION("a letter of the app that equals the typed one")
    {
        replace(u8"a가");
        app.frame();
        app.type(U'a');
        REQUIRE(tip.compose(L"나"));
        replace(u8"가a");
        app.frame();
    }
    REQUIRE(session->composing() == false);
    REQUIRE(tip.terminated == 1);
    const std::u8string kept { app.draft.text };
    REQUIRE(tip.compose(L"끝"));
    REQUIRE(host.compositions.back().text == kept + u8"끝");
}

// 버린 글자를 자리로 가린다. 그 글자의 앞뒤에서 글이 바뀌어도, 이웃한 같은 글자가 있어도 조합은 이어진다.
TEST_CASE("A dropped character is told apart by its place", "[win32][tsf][dropped-character]")
{
    const com_scope com {};
    if (com.ready() == false)
        SKIP("COM apartment initialization failed.");

    stub_host host {};
    const std::unique_ptr<luil::win32::tsf_input_session> session {
        luil::win32::tsf_input_session::create(nullptr, host),
    };
    if (session == nullptr)
        SKIP("Text Services Framework is not available on this machine.");
    host.focused = luil::text_input_target { 1 };
    slow_app app { host, *session };
    app.draft.text = u8"aba";
    app.draft.caret = 1;
    app.draft.anchor = 1;
    app.frame();
    fake_tip tip {};

    SECTION("next to the same letter")
    {
        app.type(U'a');
        app.type(U'b');
        REQUIRE(tip.compose(L"나"));
        app.frame(stalled_frame);
        REQUIRE(session->composing());
        // 앱이 둘 가운데 하나만 받거나 모두 버렸다.
        app.draft.text = GENERATE(u8"aba", u8"abba", u8"aaba");
        app.frame();
        REQUIRE(session->composing());
    }
    SECTION("a backspace took the letter before it")
    {
        app.type(U'c');
        app.type(U'\b');
        app.type(U'\b');
        app.type(U'd');
        REQUIRE(tip.compose(L"나"));
        REQUIRE(host.compositions.back().text == u8"d나ba");
        app.draft.text = u8"ba";
        app.frame();
        REQUIRE(session->composing());
        app.draft.text = u8"da";
        app.frame();
        REQUIRE(session->composing() == false);
    }
}

// 앱이 글자를 넣는 대신 다른 글을 실으면(구분 글자로 항목을 만드는 칸) 기다리지 않는다.
TEST_CASE("App text that answers a typed character is loaded at once", "[win32][tsf]")
{
    const com_scope com {};
    if (com.ready() == false)
        SKIP("COM apartment initialization failed.");

    stub_host host {};
    const std::unique_ptr<luil::win32::tsf_input_session> session {
        luil::win32::tsf_input_session::create(nullptr, host),
    };
    if (session == nullptr)
        SKIP("Text Services Framework is not available on this machine.");
    host.focused = luil::text_input_target { 1 };
    session->synchronize();
    slow_app app { host, *session };
    fake_tip tip {};
    REQUIRE(tip.compose(L"가"));
    REQUIRE(tip.commit());
    app.handle();
    app.frame();
    app.type(U' ');
    luil::text::text_edit_set_text(app.draft, {}, true);
    app.frame();
    REQUIRE(tip.compose(L"나"));
    REQUIRE(host.compositions.back().text == u8"나");
}

// 읽기 전용 칸과 조합 중에는 controller나 창이 글자를 버린다. 제어 문자는 글자가 아니다.
TEST_CASE("Characters that never reach the draft do not reach the IME document", "[win32][tsf]")
{
    const com_scope com {};
    if (com.ready() == false)
        SKIP("COM apartment initialization failed.");

    stub_host host {};
    const std::unique_ptr<luil::win32::tsf_input_session> session {
        luil::win32::tsf_input_session::create(nullptr, host),
    };
    if (session == nullptr)
        SKIP("Text Services Framework is not available on this machine.");
    session->note_typed_character(U' ');

    host.focused = luil::text_input_target { 1 };
    host.document = { u8"가", 3u, 3u };
    host.document.read_only = true;
    session->synchronize();
    session->note_typed_character(U' ');
    host.document.read_only = false;
    session->synchronize();
    session->note_typed_character(U'\r');
    session->note_typed_character(U'\x1B');

    fake_tip tip {};
    REQUIRE(tip.compose(L"나"));
    REQUIRE(host.compositions.back().text == u8"가나");
    session->note_typed_character(U' ');
    REQUIRE(tip.commit());
    REQUIRE(host.edits.size() == 1u);
    REQUIRE(host.edits[0].text == u8"가나");
}

// TIP이 직접 정한 재변환 구간은 앱의 선택과 다르다. 공통 접두·접미를 빼면 마침표나 쉼표만 거른 뒤 다른 숫자가 된다.
TEST_CASE("A TSF reconversion filters the span written by the input method", "[win32][tsf][number]")
{
    const com_scope com {};
    if (com.ready() == false)
        SKIP("COM apartment initialization failed.");

    stub_host host {};
    const auto session { luil::win32::tsf_input_session::create(nullptr, host) };
    if (session == nullptr)
        SKIP("Text Services Framework is not available on this machine.");
    host.focused = luil::text_input_target { 1 };
    const luil::number_input_range range { .minimum = 0.0, .maximum = 3600.0 };
    slow_app app { host, *session };
    app.filter = luil::number_input_filter(range);
    const bool waiting { GENERATE(false, true) };
    CAPTURE(waiting);
    const auto start = [&](const std::u8string_view text, const bool select_all = false) {
        luil::text::text_edit_set_text(app.draft, text, true);
        if (select_all)
            luil::text::text_edit_select_all(app.draft);
        app.frame();
        if (waiting)
            session->note_key(1);
    };
    fake_tip tip {};

    SECTION("the whole value is reconverted without a selection")
    {
        start(u8"1207");
        REQUIRE(tip.reconvert(0, 4, L"12.7"));
        REQUIRE(tip.commit());
        REQUIRE(host.edits.size() == 1u);
        CHECK(host.edits.front().replacement == luil::text::text_change { 0, 4, 4 });
        app.handle();
        CHECK(app.draft.text == u8"12.7");
        CHECK_FALSE(luil::check_number_input(app.draft.text, range).valid());
    }

    SECTION("the same range changes length twice and leaves both ends alone")
    {
        start(u8"13057");
        REQUIRE(tip.reconvert(1, 4, L"한글"));
        REQUIRE(tip.compose(L"3,5"));
        REQUIRE(tip.commit());
        REQUIRE(host.edits.size() == 1u);
        CHECK(host.edits.front().replacement == luil::text::text_change { 1, 3, 3 });
        app.handle();
        CHECK(app.draft.text == u8"13,57");
        CHECK(app.draft.caret == 4u);
        CHECK_FALSE(luil::check_number_input(app.draft.text, range).valid());
    }

    SECTION("rejecting a single character in a smaller range keeps the original selection")
    {
        start(u8"1207", true);
        REQUIRE(tip.reconvert(2, 3, L"."));
        REQUIRE(tip.commit());
        REQUIRE(host.edits.size() == 1u);
        CHECK(host.edits.front().replacement == luil::text::text_change { 2, 1, 1 });
        app.handle();
        CHECK(app.draft.text == u8"1207");
        CHECK(app.draft.caret == 4u);
        CHECK(app.draft.anchor == 0u);
        CHECK(app.draft.undo.empty());
    }

    SECTION("returning to the old text leaves no range for the next character")
    {
        start(u8"305");
        REQUIRE(tip.reconvert(0, 3, L"3,5"));
        REQUIRE(tip.compose(L"305"));
        REQUIRE(tip.commit());
        for (const auto& edit : host.edits)
            CHECK_FALSE(edit.replacement.has_value());
        const std::size_t count { host.edits.size() };
        REQUIRE(tip.insert(L"."));
        REQUIRE(host.edits.size() == count + 1);
        if (waiting == false)
            CHECK(host.edits.back().replacement == luil::text::text_change { 3, 0, 1 });
        app.handle();
        CHECK(app.draft.text == u8"305");
    }
}

// 거르개가 글자를 버리면 앱의 답은 오지만 글은 입력기가 보낸 것과 다르다.
TEST_CASE("The answer of a field that drops a character reloads the app text", "[win32][tsf]")
{
    const com_scope com {};
    if (com.ready() == false)
        SKIP("COM apartment initialization failed.");

    stub_host host {};
    const std::unique_ptr<luil::win32::tsf_input_session> session {
        luil::win32::tsf_input_session::create(nullptr, host),
    };
    if (session == nullptr)
        SKIP("Text Services Framework is not available on this machine.");
    host.focused = luil::text_input_target { 1 };
    session->synchronize();
    slow_app app { host, *session };
    app.filter = luil::number_input_filter({ .minimum = 0.0, .maximum = 3600.0 });
    fake_tip tip {};
    REQUIRE(tip.compose(L"1"));
    REQUIRE(tip.commit());
    app.handle();
    app.frame();
    REQUIRE(tip.compose(L"."));

    SECTION("Once every edit is answered the app text is what the next text stands on")
    {
        REQUIRE(tip.commit());
        app.handle();
        app.frame();
        REQUIRE(app.draft.text == u8"1");
        REQUIRE(tip.compose(L"5"));
        REQUIRE(host.compositions.back().text == u8"15");
        REQUIRE(tip.commit());
        app.handle();
        REQUIRE(app.draft.text == u8"15");
    }

    SECTION("The answer ends a composition that stands on the dropped character")
    {
        REQUIRE(tip.commit_then_compose(L"5"));
        app.frame(stalled_frame);
        REQUIRE(session->composing());
        app.handle();
        app.frame();
        REQUIRE(session->composing() == false);
        REQUIRE(tip.compose(L"6"));
        REQUIRE(host.compositions.back().text == u8"16");
    }

    // 앞 편집의 답이 입력기가 보낸 글과 달라도 뒤 편집의 답을 기다린다. 그 편집도 앱이 받아들인다.
    SECTION("An answer that differs does not cut short the edits still on the way")
    {
        REQUIRE(tip.commit_then_compose(L"5"));
        REQUIRE(tip.commit_then_compose(L"6"));
        app.handle(1);
        app.frame(stalled_frame);
        app.frame(stalled_frame);
        REQUIRE(session->composing());
        REQUIRE(tip.commit());
        app.handle();
        app.frame();
        REQUIRE(app.draft.text == u8"156");
        REQUIRE(tip.compose(L"7"));
        REQUIRE(host.compositions.back().text == u8"1567");
    }
}

// 보내고 비우는 칸은 초안을 새로 짓는다. 그러면 처리 번호도 0부터라 번호로는 처리한 것을 알 수 없다.
TEST_CASE("A draft the app assigns anew replaces the text the IME sent", "[win32][tsf]")
{
    const com_scope com {};
    if (com.ready() == false)
        SKIP("COM apartment initialization failed.");

    stub_host host {};
    const std::unique_ptr<luil::win32::tsf_input_session> session {
        luil::win32::tsf_input_session::create(nullptr, host),
    };
    if (session == nullptr)
        SKIP("Text Services Framework is not available on this machine.");
    host.focused = luil::text_input_target { 1 };
    session->synchronize();
    slow_app app { host, *session };
    fake_tip tip {};
    REQUIRE(tip.compose(L"하"));
    REQUIRE(tip.commit());
    app.handle();
    app.frame();
    REQUIRE(tip.compose(L"가"));
    REQUIRE(tip.commit());
    app.handle();

    SECTION("A smaller number is a new draft and is loaded at once")
    {
        app.draft = {};
        app.frame();
    }

    // 새 초안이 뒤이은 편집을 물리치며 번호를 옮겼다. 답이 온 것이므로 앱의 글을 싣는다.
    SECTION("A larger number is the answer of the new draft")
    {
        REQUIRE(tip.compose(L"나"));
        REQUIRE(tip.commit());
        app.draft = {};
        app.handle();
        REQUIRE(app.draft.text.empty());
        app.frame();
    }

    // 앞선 초안도 번호가 0이었으면 새로 지은 초안이 처리하지 않은 초안과 똑같이 보인다. 한도까지만 기다린다.
    SECTION("The same number is believed after the wait")
    {
        app.draft = {};
        app.frame();
        REQUIRE(tip.compose(L"네"));
        REQUIRE(tip.commit());
        app.handle();
        app.draft = {};
        app.frame();
        app.frame(stalled_frame);
    }

    const std::size_t compositions { host.compositions.size() };
    REQUIRE(tip.compose(L"다"));
    REQUIRE(host.compositions.size() > compositions);
    for (std::size_t index { compositions }; index < host.compositions.size(); ++index)
        REQUIRE(host.compositions[index].text == u8"다");
    app.frame();
    REQUIRE(session->composing());
    REQUIRE(tip.commit());
    app.handle();
    REQUIRE(app.draft.text == u8"다");
}

// 새 초안도 그 전에 보낸 편집을 뒤늦게 처리해 번호를 돌려준다. 그 번호는 또 다른 초안의 것이 아니다.
TEST_CASE("A late answer from before a new draft does not end the syllables typed on it", "[win32][tsf]")
{
    const com_scope com {};
    if (com.ready() == false)
        SKIP("COM apartment initialization failed.");
    stub_host host {};
    const std::unique_ptr<luil::win32::tsf_input_session> session { luil::win32::tsf_input_session::create(nullptr, host) };
    if (session == nullptr)
        SKIP("Text Services Framework is not available on this machine.");
    host.focused = luil::text_input_target { 1 };
    slow_app app { host, *session };
    app.frame();
    fake_tip tip {};
    REQUIRE(tip.compose(L"가"));
    REQUIRE(tip.commit());
    app.handle();
    app.frame();
    REQUIRE(tip.compose(L"나"));
    // 새 초안이 올 때 다음 음절을 조합하고 있었어도 같다. 그 조합은 비운 글 위에 서 있던 것이라 버린다.
    const bool started { GENERATE(false, true) };
    if (started)
        REQUIRE(tip.commit_then_compose(L"버"));
    else
        REQUIRE(tip.commit());
    app.draft = {};
    app.frame();
    REQUIRE(session->composing() == false);
    REQUIRE(tip.compose(L"다"));
    REQUIRE(tip.commit_then_compose(L"라"));
    app.handle(1);
    app.frame();
    REQUIRE(session->composing());
    REQUIRE(app.draft.text.empty());
    REQUIRE(tip.commit());
    app.handle();
    app.frame();
    REQUIRE(app.draft.text == u8"다라");
}

// 암호 칸에 초점이 있는 동안 창의 IME 문맥을 떼어 한글 모드의 IME 조합 창이 뜨지 않게 한다.
TEST_CASE("A password box detaches the window's IME context while it has focus", "[win32][tsf][secret]")
{
    const com_scope com {};
    if (com.ready() == false)
        SKIP("COM apartment initialization failed.");
    const hidden_window window {};
    REQUIRE(window.get() != nullptr);
    if (has_ime_context(window.get()) == false)
        SKIP("This machine gives windows no IME context.");

    stub_host host {};
    {
        const std::unique_ptr<luil::win32::tsf_input_session> session {
            luil::win32::tsf_input_session::create(window.get(), host),
        };
        if (session == nullptr)
            SKIP("Text Services Framework is not available on this machine.");
        session->set_window_focused(true);

        // 일반 칸은 문맥을 그대로 둔다.
        host.focused = luil::text_input_target { 1 };
        host.document = { u8"main", 4u, 4u };
        session->synchronize();
        REQUIRE(has_ime_context(window.get()));

        // 암호 칸에 서면 뗀다.
        host.focused = luil::text_input_target { 2 };
        host.document = { u8"", 0u, 0u };
        host.document.secret = true;
        session->synchronize();
        REQUIRE(has_ime_context(window.get()) == false);
        REQUIRE(session->owns_tsf_focus() == false);

        // 창이 초점을 잃으면 되돌리고, 돌아오면 다시 뗀다.
        session->set_window_focused(false);
        REQUIRE(has_ime_context(window.get()));
        session->set_window_focused(true);
        REQUIRE(has_ime_context(window.get()) == false);

        // 일반 칸으로 돌아오면 되돌린다.
        host.focused = luil::text_input_target { 1 };
        host.document = { u8"main", 4u, 4u };
        session->synchronize();
        REQUIRE(has_ime_context(window.get()));

        // 암호 칸에 선 채로 session이 사라져도 되돌린다.
        host.focused = luil::text_input_target { 2 };
        host.document = { u8"", 0u, 0u };
        host.document.secret = true;
        session->synchronize();
        REQUIRE(has_ime_context(window.get()) == false);
    }
    REQUIRE(has_ime_context(window.get()));
}

TEST_CASE("TSF posts both UTF-8 ends of a changed selection exactly once", "[win32][tsf]")
{
    stub_host host {};
    counting_sink sink {};
    const store_pointer store { luil::win32::create_text_store_for_test(host) };
    REQUIRE(store->AdviseSink(IID_ITextStoreACPSink, &sink, TS_AS_ALL_SINKS) == S_OK);
    luil::win32::reset_text_store_document_for_test(*store, luil::text_input_target { 1 }, { u8"a한b", 0u, 0u });
    bool replace { false };
    SECTION("selection only")
    {
    }
    SECTION("text and selection in the same lock")
    {
        replace = true;
    }
    TS_SELECTION_ACP selection { 1, 2, { TS_AE_START, FALSE } };
    sink.on_lock = [&]() -> HRESULT {
        if (replace)
        {
            TS_TEXTCHANGE change {};
            const HRESULT result { store->SetText(0, 1, 2, L"글", 1, &change) };
            if (FAILED(result))
                return result;
        }
        return store->SetSelection(1, &selection);
    };
    const auto lock = [&] {
        HRESULT result { E_FAIL };
        REQUIRE(store->RequestLock(TS_LF_SYNC | TS_LF_READWRITE, &result) == S_OK);
        REQUIRE(result == S_OK);
    };
    lock();
    REQUIRE(host.edits.size() == 1u);
    REQUIRE(host.edits[0].text == (replace ? u8"a글b" : u8"a한b"));
    REQUIRE(host.edits[0].offset == 1u);
    REQUIRE(host.edits[0].anchor == 4u);
    if (replace)
        CHECK(host.edits[0].replacement == luil::text::text_change { 1, 3, 3 });
    else
        CHECK_FALSE(host.edits[0].replacement.has_value());
    replace = false;
    lock();
    REQUIRE(host.edits.size() == 1u);
    selection.style.ase = TS_AE_END;
    lock();
    REQUIRE(host.edits.size() == 2u);
    REQUIRE(host.edits[1].offset == 4u);
    REQUIRE(host.edits[1].anchor == 1u);
    CHECK_FALSE(host.edits[1].replacement.has_value());
}

// 짝 없는 surrogate는 UTF-8로 옮길 수 없다. 받은 척하면 고른 글만 지워지고 TSF가 아는 길이와 문서가 어긋난다.
TEST_CASE("A text store leaves the document alone when it cannot take the text", "[win32][tsf]")
{
    stub_host host {};
    counting_sink sink {};
    const store_pointer store { luil::win32::create_text_store_for_test(host) };
    REQUIRE(store->AdviseSink(IID_ITextStoreACPSink, &sink, TS_AS_ALL_SINKS) == S_OK);
    luil::win32::reset_text_store_document_for_test(*store, luil::text_input_target { 1 }, { u8"abc", 3u, 0u });

    const WCHAR lone[] { static_cast<WCHAR>(0xD83D) };
    TS_TEXTCHANGE change { -1, -1, -1 };
    LONG start { -1 };
    LONG end { -1 };
    HRESULT written { S_OK };
    LONG length { -1 };
    sink.on_lock = [&]() -> HRESULT {
        SECTION("SetText")
        {
            written = store->SetText(0, 0, 3, lone, 1, &change);
        }
        SECTION("InsertTextAtSelection")
        {
            written = store->InsertTextAtSelection(0, lone, 1, &start, &end, &change);
        }
        SECTION("A length without a text")
        {
            written = store->SetText(0, 0, 3, nullptr, 1, &change);
        }
        return store->GetEndACP(&length);
    };
    HRESULT result { E_FAIL };
    REQUIRE(store->RequestLock(TS_LF_SYNC | TS_LF_READWRITE, &result) == S_OK);
    REQUIRE(result == S_OK);
    REQUIRE(written == E_INVALIDARG);
    REQUIRE(length == 3);
    REQUIRE(change.acpNewEnd == -1);
    REQUIRE(end == -1);
    REQUIRE(host.edits.empty());
}

// TSF는 C++ 예외를 모른다. 예외가 입력기까지 거슬러 가면 TSF가 잠금의 끝을 보지 못해 뒤의 입력이 앱에 닿지 않는다.
TEST_CASE("A text store answers a failure instead of throwing into TSF", "[win32][tsf][exception-barrier]")
{
    stub_host host {};
    counting_sink sink {};
    const store_pointer store { luil::win32::create_text_store_for_test(host) };
    REQUIRE(store->AdviseSink(IID_ITextStoreACPSink, &sink, TS_AS_ALL_SINKS) == S_OK);
    luil::win32::reset_text_store_document_for_test(*store, luil::text_input_target { 1 }, { u8"abc", 3u, 3u });

    HRESULT expected { E_FAIL };
    SECTION("Anything")
    {
        host.fail = [] { throw std::runtime_error { "host" }; };
    }
    SECTION("Out of memory")
    {
        host.fail = [] { throw std::bad_alloc {}; };
        expected = E_OUTOFMEMORY;
    }
    HRESULT placed { S_OK };
    HRESULT screen { S_OK };
    sink.on_lock = [&]() -> HRESULT {
        RECT area {};
        BOOL clipped { FALSE };
        placed = store->GetTextExt(0, 0, 1, &area, &clipped);
        screen = store->GetScreenExt(0, &area);
        return store->InsertTextAtSelection(0, L"x", 1, nullptr, nullptr, nullptr);
    };
    HRESULT result { E_FAIL };
    REQUIRE(store->RequestLock(TS_LF_SYNC | TS_LF_READWRITE, &result) == expected);
    REQUIRE(placed == expected);
    REQUIRE(screen == expected);

    // 다음 잠금은 정상이다.
    host.fail = {};
    REQUIRE(store->RequestLock(TS_LF_SYNC | TS_LF_READWRITE, &result) == S_OK);
    REQUIRE(result == S_OK);
    REQUIRE(placed == S_OK);
    REQUIRE(host.edits.size() == 1u);
    REQUIRE(host.edits[0].text == u8"abcxx");
}

// 필기나 음성 입력기는 창 메시지 밖에서 글을 넣는다. 거기에는 창 프로시저의 방벽도 없다.
TEST_CASE("Text typed after the app side threw still reaches it", "[win32][tsf][exception-barrier]")
{
    const com_scope com {};
    if (com.ready() == false)
        SKIP("COM apartment initialization failed.");
    stub_host host {};
    std::unique_ptr<luil::win32::tsf_input_session> session { luil::win32::tsf_input_session::create(nullptr, host) };
    if (session == nullptr)
        SKIP("Text Services Framework is not available on this machine.");
    host.focused = luil::text_input_target { 1 };
    host.document = { u8"main", 4u, 4u };
    session->synchronize();
    REQUIRE(session->owns_tsf_focus());

    int thrown { 0 };
    host.fail = [&thrown] {
        ++thrown;
        throw std::runtime_error { "host" };
    };
    SECTION("While the edit session runs at once")
    {
        fake_tip tip {};
        static_cast<void>(tip.insert(L"x"));
        REQUIRE(thrown == 1);
        host.fail = {};
        for (std::size_t round { 1 }; round <= 3; ++round)
        {
            REQUIRE(tip.insert(L"y"));
            REQUIRE(host.edits.size() == round);
        }
    }
    SECTION("While the edit session runs from the message loop")
    {
        fake_tip tip {};
        REQUIRE(tip.insert_later(L"x"));
        const auto deadline { std::chrono::steady_clock::now() + std::chrono::seconds { 3 } };
        while (thrown == 0 && std::chrono::steady_clock::now() < deadline)
        {
            MSG message {};
            while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
            {
                TranslateMessage(&message);
                DispatchMessageW(&message);
            }
            MsgWaitForMultipleObjects(0, nullptr, FALSE, 5, QS_ALLINPUT);
        }
        REQUIRE(tip.granted_later);
        REQUIRE(thrown == 1);
        host.fail = {};
        for (std::size_t round { 1 }; round <= 3; ++round)
        {
            REQUIRE(tip.insert(L"y"));
            REQUIRE(host.edits.size() == round);
        }
    }
    SECTION("While the session goes away in the middle of a composition")
    {
        luil::win32::start_session_composition_for_test(*session);
        REQUIRE(session->composing());
        // 소멸자는 던질 수 없다. 거두지 않으면 프로세스가 끝난다.
        session.reset();
        REQUIRE(thrown == 1);
        REQUIRE(host.edits.empty());
    }
}

// surrogate 쌍은 갈라지지 않으므로 그 가운데를 가리킨 구간은 글자 시작으로 당겨진다. 받은 자리를 그대로 답하면
// TIP이 아는 글과 문서가 한 단위씩 어긋난다.
TEST_CASE("A text store reports the range it changed when an end falls inside a surrogate pair", "[win32][tsf]")
{
    struct expectation
    {
        LONG start;
        LONG end;
        std::wstring_view inserted;
        TS_TEXTCHANGE change;
        std::u8string_view text;
    };
    // "a😀b"는 ACP로 a(0) 😀(1, 2) b(3)다.
    const expectation cases[] {
        { 2, 3, L"x", { 1, 3, 2 }, u8"axb" },
        { 1, 2, L"x", { 1, 1, 2 }, u8"ax😀b" },
        { 2, 2, L"😁", { 1, 1, 3 }, u8"a😁😀b" },
        { 1, 3, L"xy", { 1, 3, 3 }, u8"axyb" },
    };
    for (const expectation& expected : cases)
    {
        stub_host host {};
        counting_sink sink {};
        const store_pointer store { luil::win32::create_text_store_for_test(host) };
        REQUIRE(store->AdviseSink(IID_ITextStoreACPSink, &sink, TS_AS_ALL_SINKS) == S_OK);
        luil::win32::reset_text_store_document_for_test(*store, luil::text_input_target { 1 }, { u8"a😀b", 0u, 0u });

        TS_TEXTCHANGE change { -1, -1, -1 };
        sink.on_lock = [&]() -> HRESULT {
            return store->SetText(0, expected.start, expected.end, expected.inserted.data(), static_cast<ULONG>(expected.inserted.size()), &change);
        };
        HRESULT result { E_FAIL };
        REQUIRE(store->RequestLock(TS_LF_SYNC | TS_LF_READWRITE, &result) == S_OK);
        REQUIRE(result == S_OK);
        CHECK(change.acpStart == expected.change.acpStart);
        CHECK(change.acpOldEnd == expected.change.acpOldEnd);
        CHECK(change.acpNewEnd == expected.change.acpNewEnd);
        REQUIRE(host.edits.size() == 1u);
        CHECK(host.edits[0].text == expected.text);
    }
}

// 앱의 글에 잘못된 바이트가 섞여도 읽는 글과 알린 길이가 같아야 한다.
TEST_CASE("A text store reads broken UTF-8 as replacement characters of the same length", "[win32][tsf]")
{
    stub_host host {};
    counting_sink sink {};
    const store_pointer store { luil::win32::create_text_store_for_test(host) };
    REQUIRE(store->AdviseSink(IID_ITextStoreACPSink, &sink, TS_AS_ALL_SINKS) == S_OK);
    std::u8string broken { u8"가" };
    broken.push_back(static_cast<char8_t>(0xFF));
    broken += u8"😀";
    luil::win32::reset_text_store_document_for_test(*store, luil::text_input_target { 1 }, { broken, 0u, 0u });

    LONG length { -1 };
    WCHAR buffer[8] {};
    ULONG read { 0 };
    sink.on_lock = [&]() -> HRESULT {
        TS_RUNINFO run {};
        ULONG runs { 0 };
        LONG next { 0 };
        const HRESULT measured { store->GetEndACP(&length) };
        return FAILED(measured) ? measured : store->GetText(0, -1, buffer, 8, &read, &run, 1, &runs, &next);
    };
    HRESULT result { E_FAIL };
    REQUIRE(store->RequestLock(TS_LF_SYNC | TS_LF_READ, &result) == S_OK);
    REQUIRE(result == S_OK);
    REQUIRE(length == 4);
    REQUIRE(std::wstring_view { buffer, read } == L"가\xFFFD😀");
}

// `ITextStoreACP2` 계약: sink는 하나만 살고, 같은 COM identity의
// 재등록만 mask 갱신으로 허용한다.
TEST_CASE("A text store enforces the sink identity contract", "[win32][tsf]")
{
    stub_host host {};
    counting_sink sink {};
    const store_pointer store { luil::win32::create_text_store_for_test(host) };

    REQUIRE(store->AdviseSink(IID_ITextStoreACPSink, &sink, TS_AS_ALL_SINKS) == S_OK);

    SECTION("Re-advising the same sink only updates the mask")
    {
        REQUIRE(store->AdviseSink(IID_ITextStoreACPSink, &sink, TS_AS_SEL_CHANGE) == S_OK);
        luil::win32::reset_text_store_document_for_test(*store, luil::text_input_target { 1 }, { u8"a", 1u, 1u });
        REQUIRE(sink.text_changes == 0);
        REQUIRE(sink.selection_changes == 1);
        REQUIRE(sink.layout_changes == 0);
    }

    SECTION("A different sink is rejected while one is registered")
    {
        counting_sink other {};
        REQUIRE(store->AdviseSink(IID_ITextStoreACPSink, &other, TS_AS_ALL_SINKS) == CONNECT_E_ADVISELIMIT);
        REQUIRE(other.references == 0u);

        // 기존 sink의 연결은 그대로다.
        luil::win32::reset_text_store_document_for_test(*store, luil::text_input_target { 1 }, { u8"a", 1u, 1u });
        REQUIRE(sink.text_changes == 1);
        REQUIRE(other.text_changes == 0);
    }

    SECTION("Only the registered sink can unadvise itself")
    {
        counting_sink other {};
        REQUIRE(store->UnadviseSink(&other) == CONNECT_E_NOCONNECTION);

        REQUIRE(store->UnadviseSink(&sink) == S_OK);
        REQUIRE(sink.references == 0u);
        // 이미 떼어낸 뒤에는 등록된 sink가 없다.
        REQUIRE(store->UnadviseSink(&sink) == CONNECT_E_NOCONNECTION);
    }
}

// sink가 mask로 청약한 알림만 받아야 한다.
TEST_CASE("A text store only sends notifications the sink subscribed to", "[win32][tsf]")
{
    stub_host host {};
    counting_sink sink {};
    const store_pointer store { luil::win32::create_text_store_for_test(host) };

    REQUIRE(store->AdviseSink(IID_ITextStoreACPSink, &sink, TS_AS_TEXT_CHANGE | TS_AS_LAYOUT_CHANGE) == S_OK);
    luil::win32::reset_text_store_document_for_test(*store, luil::text_input_target { 1 }, { u8"main", 4u, 4u });
    REQUIRE(sink.text_changes == 1);
    REQUIRE(sink.selection_changes == 0);
    REQUIRE(sink.layout_changes == 1);

    // 재등록으로 바꾼 mask는 다음 알림부터 적용된다.
    REQUIRE(store->AdviseSink(IID_ITextStoreACPSink, &sink, TS_AS_SEL_CHANGE) == S_OK);
    luil::win32::reset_text_store_document_for_test(*store, luil::text_input_target { 1 }, { u8"other", 5u, 5u });
    REQUIRE(sink.text_changes == 1);
    REQUIRE(sink.selection_changes == 1);
    REQUIRE(sink.layout_changes == 1);
}

namespace {
    // 마지막 조합 표시다. 없을 때 글을 읽으면 던진다. 제품이 틀려 조합이 없으면 시험이 멈추지 않고 그 자리에서 실패한다.
    class shown_composition : public std::optional<luil::text_composition_event>
    {
    public:
        using optional::optional;
        using optional::operator=;

        [[nodiscard]] const luil::text_composition_event* operator->() const
        {
            return &value();
        }
    };

    // 입력의 표까지 흉내 낸 앱이다. 키와 글자는 input thread를 거쳐 앱의 inbox에 들어가고, 조합 표시와 확정은 곧바로 들어간다.
    // tree에는 그것을 짓기 전에 처리한 표가 실린다. input thread, 앱, 화면은 시험이 시킬 때만 움직인다.
    class ticketed_app final : public luil::win32::tsf_host
    {
    public:
        using work = std::function<void(luil::text::text_edit_state&)>;

        [[nodiscard]] std::optional<luil::text_input_target> focused_text_target() const override
        {
            return focused;
        }

        [[nodiscard]] luil::win32::shadow_document committed_document() const override
        {
            return tree_;
        }

        // 한 바이트를 1픽셀로 본다.
        [[nodiscard]] std::optional<RECT> text_screen_rect(const luil::win32::shadow_document&, const std::size_t begin, const std::size_t end) const override
        {
            return RECT { static_cast<LONG>(begin), 0, static_cast<LONG>(end), 20 };
        }

        void post_composition(luil::text_composition_event event) override
        {
            shown = event.composing ? std::optional { std::move(event) } : std::nullopt;
            post({});
        }

        void post_edit(luil::text_edit_request request) override
        {
            edits.push_back(request);
            post([this, request = std::move(request)](luil::text::text_edit_state& state) {
                if (holds_edits)
                    held_edits_.push_back(request);
                else
                    apply(state, request);
            });
        }

        [[nodiscard]] std::uint64_t posted_ticket() const override
        {
            return ticketed ? posted_ : 0;
        }

        [[nodiscard]] std::uint64_t handled_ticket() const override
        {
            return ticketed ? tree_ticket_ : 0;
        }

        // 앱의 inbox에 넣는다.
        void post(work message)
        {
            inbox_.emplace_back(++posted_, std::move(message));
        }

        // 입력기가 먹지 않은 키다. `message`는 input thread가 그 키로 앱에 보내는 것이다. 비면 키는 아무 메시지도 내지 않는다.
        void press(work message)
        {
            keys_.push_back({ ++last_input_, std::move(message), false });
            session->note_key(last_input_);
        }

        // 붙여넣기 키다. input thread는 클립보드를 읽으라고 청하고, UI thread가 읽어 앱에 보낸다.
        void press_paste(work message)
        {
            keys_.push_back({ ++last_input_, std::move(message), true });
            session->note_key(last_input_);
        }

        // 입력기가 먹지 않은 글자다. 키가 먼저 가고 글자가 뒤따른다.
        void type(const char32_t character)
        {
            press({});
            keys_.push_back({ ++last_input_, edit(character == U'\b' ? luil::text::text_edit_command::backspace : luil::text::text_edit_command::insert, character == U'\b' ? std::u8string {} : luil::text::text_edit_encode_utf8(character)), false });
            session->note_typed_character(character, last_input_);
        }

        [[nodiscard]] work edit(const luil::text::text_edit_command command, const std::u8string& text = {})
        {
            luil::text_edit_request request {};
            request.target = luil::text_input_target { 1 };
            request.command = command;
            request.text = text;
            return [this, request](luil::text::text_edit_state& state) {
                if (request.text.empty() || request.text != refused)
                    luil::apply_text_edit(state, request, filter);
            };
        }

        // input thread가 밀린 입력을 처리한다. 앱으로 가는 메시지가 나가고, UI thread로 가는 알림은 `report`까지 밀려 있다.
        void input(const std::size_t count = std::numeric_limits<std::size_t>::max())
        {
            for (std::size_t done { 0 }; done < count && keys_.empty() == false; ++done)
            {
                raw_input next { std::move(keys_.front()) };
                keys_.erase(keys_.begin());
                if (next.message && next.paste == false)
                    post(std::exchange(next.message, {}));
                reports_.push_back(std::move(next));
            }
        }

        // UI thread가 밀린 알림을 처리한다.
        void report()
        {
            for (raw_input& answered : std::exchange(reports_, {}))
            {
                if (answered.paste)
                {
                    post(std::move(answered.message));
                    session->note_posted_edit();
                }
                session->note_input_report(answered.ticket);
            }
        }

        // 앱이 밀린 메시지를 앞에서부터 처리한다.
        void handle(const std::size_t count = std::numeric_limits<std::size_t>::max())
        {
            for (std::size_t done { 0 }; done < count && inbox_.empty() == false; ++done)
            {
                auto [ticket, message] { std::move(inbox_.front()) };
                inbox_.erase(inbox_.begin());
                if (message)
                    message(draft);
                handled_ = ticket;
            }
        }

        // 받아 둔 편집을 앞에서부터 적용한다.
        void apply_held(const std::size_t count = std::numeric_limits<std::size_t>::max())
        {
            for (std::size_t done { 0 }; done < count && held_edits_.empty() == false; ++done)
            {
                apply(draft, held_edits_.front());
                held_edits_.erase(held_edits_.begin());
            }
        }

        // 지금 초안을 실은 tree로 frame을 그린다. `later`만큼 뒤에 그린 것으로 친다.
        void frame(const std::chrono::steady_clock::duration later = {})
        {
            const auto view { luil::make_text_input_view(draft, std::nullopt, luil::text_input_target { 1 }) };
            tree_ = { view.text, view.caret, view.anchor, view.applied_sequence };
            tree_.read_only = read_only;
            tree_ticket_ = handled_;
            session->synchronize(std::chrono::steady_clock::now() + later);
        }

        // 모두 한 번씩 돈다.
        void settle(const std::chrono::steady_clock::duration later = {})
        {
            input();
            report();
            handle();
            frame(later);
        }

        [[nodiscard]] bool idle() const noexcept
        {
            return inbox_.empty() && keys_.empty() && reports_.empty();
        }

        luil::win32::tsf_input_session* session { nullptr };
        std::optional<luil::text_input_target> focused { luil::text_input_target { 1 } };
        luil::text::text_edit_state draft {};
        luil::text_insert_filter filter {};
        // 앱의 처리 함수가 받고도 넣지 않는 글자다. 초안은 버린 것을 모른다 (`filter`와 다르다).
        std::u8string refused {};
        shown_composition shown {};
        std::vector<luil::text_edit_request> edits {};
        // 참이면 편집을 받아 두는 앱이다. 글은 `apply_held`에서 바뀐다.
        bool holds_edits { false };
        // 거짓이면 표를 모르는 host다.
        bool ticketed { true };
        // 거짓이면 처리 번호를 돌려주지 않는 앱이다.
        bool numbered { true };
        bool read_only { false };

    private:
        void apply(luil::text::text_edit_state& state, const luil::text_edit_request& request) const
        {
            const std::uint64_t before { state.applied_sequence };
            luil::apply_text_edit(state, request, filter);
            if (numbered == false)
                state.applied_sequence = before;
        }

        struct raw_input
        {
            std::uint64_t ticket { 0 };
            work message {};
            bool paste { false };
        };

        luil::win32::shadow_document tree_ {};
        std::vector<std::pair<std::uint64_t, work>> inbox_ {};
        std::vector<luil::text_edit_request> held_edits_ {};
        std::vector<raw_input> keys_ {};
        std::vector<raw_input> reports_ {};
        std::uint64_t posted_ { 0 };
        std::uint64_t handled_ { 0 };
        std::uint64_t tree_ticket_ { 0 };
        std::uint64_t last_input_ { 0 };
    };

    // 입력기 연결을 하나 살려 둔다. TSF는 thread의 마지막 연결이 끊긴 뒤 다시 잇는 데 오래 걸릴 수 있다.
    struct tsf_keeper
    {
        ticketed_app app {};
        std::unique_ptr<luil::win32::tsf_input_session> session { luil::win32::tsf_input_session::create(nullptr, app) };
    };

    // 결과를 미리 알 수 없는 키 하나와, 그 뒤에 친 음절이 들어갈 자리다.
    struct key_case
    {
        const char* name;
        std::u8string_view before;
        std::size_t caret;
        std::size_t anchor;
        std::function<void(ticketed_app&)> press;
        // 앱의 글에서 새 음절을 뺀 나머지다. 음절은 둘 사이에 들어간다.
        std::u8string_view head;
        std::u8string_view tail;
    };

    [[nodiscard]] std::vector<key_case> unanswered_keys()
    {
        using luil::text::text_edit_command;
        const auto edit = [](const text_edit_command command, const std::u8string& text = {}) {
            return [command, text](ticketed_app& app) { app.press(app.edit(command, text)); };
        };
        return {
            { "Enter in a multiline box", u8"가", 3, 3, edit(text_edit_command::insert, u8"\n"), u8"가\n", u8"" },
            { "Enter that sends and clears", u8"가", 3, 3, [](ticketed_app& app) { app.press([](luil::text::text_edit_state& state) { luil::text::text_edit_set_text(state, u8"", true); }); }, u8"", u8"" },
            { "Enter that assigns a new draft", u8"가", 3, 3, [](ticketed_app& app) { app.press([](luil::text::text_edit_state& state) { state = {}; }); }, u8"", u8"" },
            { "paste", u8"가", 3, 3, [](ticketed_app& app) { app.press_paste(app.edit(text_edit_command::insert, u8"붙임")); }, u8"가붙임", u8"" },
            { "arrow", u8"가", 3, 3, edit(text_edit_command::move_left), u8"", u8"가" },
            { "forward delete", u8"마바", 0, 0, edit(text_edit_command::delete_forward), u8"", u8"바" },
            { "cut", u8"마바", 0, 3, edit(text_edit_command::cut), u8"", u8"바" },
            { "undo", u8"가나", 6, 6, [](ticketed_app& app) { app.press([](luil::text::text_edit_state& state) { luil::text::text_edit_set_text(state, u8"가", true); }); }, u8"가", u8"" },
            { "a key without an effect", u8"가", 3, 3, [](ticketed_app& app) { app.press({}); }, u8"가", u8"" },
        };
    }
}

// 키의 결과는 앱을 거쳐 늦게 온다. 그 전에 시작한 음절은 앱이 글을 바꾼 것으로 읽히지 않고 답으로 온 글 위에 들어간다.
TEST_CASE("Syllables composed before a key comes back land where the key left the caret", "[win32][tsf][unanswered-key]")
{
    const com_scope com {};
    if (com.ready() == false)
        SKIP("COM apartment initialization failed.");

    const tsf_keeper keeper {};
    for (const key_case& key : unanswered_keys())
    {
        CAPTURE(key.name);
        ticketed_app app {};
        const std::unique_ptr<luil::win32::tsf_input_session> session { luil::win32::tsf_input_session::create(nullptr, app) };
        if (session == nullptr)
            SKIP("Text Services Framework is not available on this machine.");
        app.session = session.get();
        app.draft.text = key.before;
        app.draft.caret = key.caret;
        app.draft.anchor = key.anchor;
        app.frame();
        fake_tip tip {};
        key.press(app);

        const auto around = [&key](const std::u8string_view inserted) { return std::u8string { key.head } + std::u8string { inserted } + std::u8string { key.tail }; };
        SECTION("answered while composing")
        {
            REQUIRE(tip.compose(L"나"));
            app.settle();
            REQUIRE(session->composing());
            REQUIRE(tip.terminated == 0);
            // 화면의 조합도 답으로 온 글 위에 있다.
            REQUIRE(app.shown.has_value());
            REQUIRE(app.shown->text == around(u8"나"));
            REQUIRE(app.shown->composing_begin == key.head.size());
            REQUIRE(app.shown->composing_end == key.head.size() + 3);
            REQUIRE(tip.commit_then_compose(L"다"));
            app.settle();
            REQUIRE(session->composing());
            REQUIRE(app.shown->text == around(u8"나다"));
            REQUIRE(tip.commit());
            app.settle();
            REQUIRE(app.draft.text == around(u8"나다"));
        }
        SECTION("answered after the commit")
        {
            app.input();
            REQUIRE(tip.compose(L"나"));
            REQUIRE(tip.commit());
            app.settle();
            REQUIRE(app.draft.text == around(u8"나"));
        }
        SECTION("answered after the next syllable started")
        {
            app.input();
            REQUIRE(tip.compose(L"나"));
            REQUIRE(tip.commit_then_compose(L"다"));
            app.settle();
            REQUIRE(session->composing());
            REQUIRE(app.shown->text == around(u8"나다"));
            REQUIRE(tip.commit());
            app.settle();
            REQUIRE(app.draft.text == around(u8"나다"));
        }
        SECTION("the composition is shown before the key is handled")
        {
            // 조합 표시가 키보다 먼저 앱에 닿았다. 그 표시까지 처리한 tree는 키의 답이 아니다.
            REQUIRE(tip.compose(L"나"));
            app.handle();
            app.frame();
            app.settle();
            REQUIRE(session->composing());
            REQUIRE(tip.commit());
            app.settle();
            REQUIRE(app.draft.text == around(u8"나"));
        }
        // 다음 조합은 앱의 글 위에서 시작한다. TIP의 문서도 앱의 글로 돌아왔다.
        app.settle();
        const std::u8string settled { app.draft.text };
        REQUIRE(tip.compose(L"라"));
        app.settle();
        REQUIRE(session->composing());
        REQUIRE(app.shown->text.size() == settled.size() + 3);
        REQUIRE(tip.commit());
        app.settle();
        REQUIRE(app.draft.text.size() == settled.size() + 3);
    }
}

// 기다리는 것은 키의 답까지다. 답이 온 뒤에 앱이 글을 바꾸면 조합을 버리고, 언제나 앱의 글은 덮이지 않는다.
TEST_CASE("App text that changes after a key is answered ends the composition", "[win32][tsf][unanswered-key]")
{
    const com_scope com {};
    if (com.ready() == false)
        SKIP("COM apartment initialization failed.");
    ticketed_app app {};
    const std::unique_ptr<luil::win32::tsf_input_session> session { luil::win32::tsf_input_session::create(nullptr, app) };
    if (session == nullptr)
        SKIP("Text Services Framework is not available on this machine.");
    app.session = session.get();
    app.draft.text = u8"가";
    app.draft.caret = 3;
    app.draft.anchor = 3;
    app.frame();
    fake_tip tip {};
    const auto replace = [&app](const std::u8string& text) {
        app.post([text](luil::text::text_edit_state& state) { luil::text::text_edit_set_text(state, text, true); });
    };
    using luil::text::text_edit_command;

    SECTION("the answer moved the composition")
    {
        app.press(app.edit(text_edit_command::insert, u8"\n"));
        REQUIRE(tip.compose(L"나"));
        app.settle();
        REQUIRE(session->composing());
        replace(u8"앱의 글");
        app.settle();
        REQUIRE(session->composing() == false);
        REQUIRE(tip.terminated == 1);
        REQUIRE(app.draft.text == u8"앱의 글");
        REQUIRE(app.shown.has_value() == false);
    }
    SECTION("the key had no effect")
    {
        app.press({});
        REQUIRE(tip.compose(L"나"));
        app.settle();
        REQUIRE(session->composing());
        replace(u8"앱의 글");
        app.settle();
        REQUIRE(session->composing() == false);
        REQUIRE(app.draft.text == u8"앱의 글");
    }
    SECTION("the answer never came")
    {
        // input thread의 알림이 사라졌다. 한도가 지나면 앱의 변경을 다시 앱의 변경으로 본다.
        app.press({});
        REQUIRE(tip.compose(L"나"));
        app.handle();
        app.frame(stalled_frame);
        app.handle();
        app.frame();
        REQUIRE(session->composing());
        replace(u8"앱의 글");
        app.handle();
        app.frame();
        REQUIRE(session->composing() == false);
        REQUIRE(app.draft.text == u8"앱의 글");
    }
    SECTION("the app takes a typed character and then removes it")
    {
        // 글자의 답은 이미 왔다. 뒤의 확정이 아직 앱에 가는 중이어도 앱이 바꾼 글이다.
        app.type(U' ');
        REQUIRE(tip.compose(L"나"));
        app.settle();
        REQUIRE(app.draft.text == u8"가 ");
        REQUIRE(session->composing());
        REQUIRE(tip.commit_then_compose(L"다"));
        luil::text::text_edit_set_text(app.draft, u8"가", true);
        app.frame();
        REQUIRE(session->composing() == false);
        REQUIRE(tip.terminated == 1);
    }
    SECTION("the app removes its own letters after it took the same one")
    {
        replace(u8"a가a");
        app.settle();
        app.type(U'a');
        REQUIRE(tip.compose(L"나"));
        app.settle();
        REQUIRE(app.draft.text == u8"a가aa");
        REQUIRE(session->composing());
        replace(u8"가");
        app.settle();
        REQUIRE(session->composing() == false);
        REQUIRE(app.draft.text == u8"가");
    }
    SECTION("the host does not know tickets")
    {
        app.ticketed = false;
        app.press({});
        REQUIRE(tip.compose(L"나"));
        app.settle(stalled_frame);
        REQUIRE(session->composing());
        replace(u8"앱의 글");
        app.settle();
        REQUIRE(session->composing() == false);
        REQUIRE(app.draft.text == u8"앱의 글");
    }
    SECTION("the app changed its text before it handled the key")
    {
        // 키의 답과 갈리지 않는다. 조합은 이어지지만 앱의 글은 그대로 남는다.
        replace(u8"앱의 글");
        app.press(app.edit(text_edit_command::insert, u8"\n"));
        REQUIRE(tip.compose(L"나"));
        app.handle(1);
        app.frame();
        REQUIRE(session->composing());
        app.settle();
        REQUIRE(tip.commit());
        app.settle();
        REQUIRE(app.draft.text == u8"앱의 글\n나");
    }
    SECTION("the app drops the commit")
    {
        // 답을 기다리는 동안 보낸 확정을 앱이 버렸다. 버린 글이 입력기에 남지 않는다.
        app.press({});
        REQUIRE(tip.compose(L"나"));
        app.filter = [](std::u8string_view) { return std::u8string {}; };
        REQUIRE(tip.commit());
        app.settle();
        app.filter = {};
        REQUIRE(tip.compose(L"다"));
        app.settle();
        REQUIRE(session->composing());
        REQUIRE(app.shown->text == u8"가다");
        REQUIRE(tip.commit());
        app.settle();
        REQUIRE(app.draft.text == u8"가다");
    }
    SECTION("the box became read-only and came back")
    {
        app.press({});
        REQUIRE(tip.compose(L"나"));
        app.read_only = true;
        app.settle();
        REQUIRE(session->composing() == false);
        app.read_only = false;
        app.settle();
        app.settle();
        REQUIRE(app.draft.text == u8"가");
        REQUIRE(app.edits.empty());
    }
}

// 앱이 처리했는지를 표로 안다. 번호가 0인 첫 초안에서 앱이 오래 멈춰도 이어 친 음절이 남는다.
TEST_CASE("Syllables land in an unnumbered draft while the app stalls", "[win32][tsf][unanswered-key]")
{
    const com_scope com {};
    if (com.ready() == false)
        SKIP("COM apartment initialization failed.");
    ticketed_app app {};
    const std::unique_ptr<luil::win32::tsf_input_session> session { luil::win32::tsf_input_session::create(nullptr, app) };
    if (session == nullptr)
        SKIP("Text Services Framework is not available on this machine.");
    app.session = session.get();
    app.frame();
    fake_tip tip {};
    REQUIRE(tip.compose(L"가"));
    REQUIRE(tip.commit_then_compose(L"나"));
    app.frame(stalled_frame);
    app.frame(stalled_frame);
    REQUIRE(session->composing());

    SECTION("the app answers")
    {
        REQUIRE(tip.commit_then_compose(L"다"));
        app.frame(stalled_frame);
        app.settle();
        REQUIRE(session->composing());
        REQUIRE(tip.commit());
        app.settle();
        REQUIRE(app.draft.text == u8"가나다");
    }
    SECTION("the app dropped the edit without a number")
    {
        // 처리하고도 글과 번호가 그대로다. 그때부터 한도까지만 기다린다.
        app.numbered = false;
        app.filter = [](std::u8string_view) { return std::u8string {}; };
        app.settle();
        REQUIRE(session->composing());
        app.frame(3 * stalled_frame);
        REQUIRE(session->composing() == false);
        REQUIRE(app.draft.text.empty());
    }
}

// 번호가 0인 초안을 새로 지으면 번호가 그대로다. 앱이 편집을 처리한 것을 표로 알므로 한도를 기다리지 않고 앱의 글로 돌아간다.
TEST_CASE("Syllables typed after a zero draft was assigned anew all land", "[win32][tsf][unanswered-key]")
{
    const com_scope com {};
    if (com.ready() == false)
        SKIP("COM apartment initialization failed.");
    ticketed_app app {};
    const std::unique_ptr<luil::win32::tsf_input_session> session { luil::win32::tsf_input_session::create(nullptr, app) };
    if (session == nullptr)
        SKIP("Text Services Framework is not available on this machine.");
    app.session = session.get();
    app.frame();
    fake_tip tip {};
    REQUIRE(tip.compose(L"네"));

    SECTION("the app clears the draft as it takes the text")
    {
        REQUIRE(tip.commit());
        app.handle();
        app.draft = {};
        app.frame(std::chrono::milliseconds { 30 });
        REQUIRE(tip.compose(L"가"));
        REQUIRE(app.shown->text == u8"가");
        app.frame(std::chrono::milliseconds { 200 });
        REQUIRE(tip.commit_then_compose(L"나"));
        app.settle(std::chrono::milliseconds { 400 });
        REQUIRE(session->composing());
        REQUIRE(app.shown->text == u8"가나");
        REQUIRE(tip.commit());
        app.settle(std::chrono::milliseconds { 600 });
        REQUIRE(app.draft.text == u8"가나");
        REQUIRE(tip.terminated == 0);
    }
    SECTION("the next syllable had started")
    {
        // 그 조합은 보낸 글 위에 서 있다. 이어 치는 동안에는 남고, 확정은 비운 글에 들어간다.
        REQUIRE(tip.commit_then_compose(L"가"));
        app.handle();
        app.draft = {};
        app.frame(std::chrono::milliseconds { 30 });
        REQUIRE(session->composing());
        REQUIRE(tip.commit_then_compose(L"나"));
        app.settle(std::chrono::milliseconds { 200 });
        REQUIRE(session->composing());
        REQUIRE(app.shown->text == u8"가나");
        REQUIRE(tip.commit());
        app.settle(std::chrono::milliseconds { 400 });
        REQUIRE(app.draft.text == u8"가나");
        REQUIRE(tip.terminated == 0);
    }
    SECTION("the app applies the text later")
    {
        // 받아 두고 나중에 적용하는 앱도 처음에는 똑같이 보인다. 뒤늦은 번호는 그 편집의 답이다.
        REQUIRE(tip.commit());
        app.handle();
        const luil::text::text_edit_state applied { std::exchange(app.draft, {}) };
        app.frame(std::chrono::milliseconds { 30 });
        REQUIRE(tip.compose(L"가"));
        app.settle(std::chrono::milliseconds { 200 });
        app.draft = applied;
        app.frame(std::chrono::milliseconds { 300 });
        REQUIRE(session->composing());
        REQUIRE(app.shown->text == u8"네가");
        REQUIRE(tip.commit());
        app.settle(std::chrono::milliseconds { 400 });
        REQUIRE(app.draft.text == u8"네가");
    }
    SECTION("the app changes its text after the clear")
    {
        // 편집의 답이 아니라 앱이 바꾼 글이다. 조합을 버린다.
        REQUIRE(tip.commit());
        app.handle();
        app.draft = {};
        app.frame(std::chrono::milliseconds { 30 });
        REQUIRE(tip.compose(L"가"));
        luil::text::text_edit_set_text(app.draft, u8"앱의 글", true);
        app.settle(std::chrono::milliseconds { 100 });
        REQUIRE(session->composing() == false);
        REQUIRE(app.draft.text == u8"앱의 글");
    }
    app.settle(2 * stalled_frame);
    REQUIRE(session->wait_deadline().has_value() == false);
    const std::u8string settled { app.draft.text };
    REQUIRE(tip.compose(L"끝"));
    REQUIRE(app.shown->text == settled + u8"끝");
}

// 번호를 돌려주지 않는 앱이 확정을 받아 두었다가 적용한다. 처음에는 버린 것과 똑같이 보여 앱의 글을 싣지만, 뒤늦은 글은 그 답이다.
TEST_CASE("A syllable typed before an app without numbers applies the last commit lands", "[win32][tsf][unanswered-key]")
{
    const com_scope com {};
    if (com.ready() == false)
        SKIP("COM apartment initialization failed.");
    ticketed_app app {};
    const std::unique_ptr<luil::win32::tsf_input_session> session { luil::win32::tsf_input_session::create(nullptr, app) };
    if (session == nullptr)
        SKIP("Text Services Framework is not available on this machine.");
    app.session = session.get();
    app.numbered = false;
    app.frame();
    fake_tip tip {};
    if (GENERATE(false, true))
    {
        REQUIRE(tip.compose(L"말"));
        REQUIRE(tip.commit());
        app.settle();
    }
    const luil::text::text_edit_state before { app.draft };
    REQUIRE(tip.compose(L"가"));
    REQUIRE(tip.commit());
    app.handle();
    const luil::text::text_edit_state applied { std::exchange(app.draft, before) };
    app.frame(std::chrono::milliseconds { 30 });
    REQUIRE(tip.compose(L"나"));
    app.settle(std::chrono::milliseconds { 100 });
    REQUIRE(session->composing());

    SECTION("the app applies it")
    {
        app.draft = applied;
        app.frame(std::chrono::milliseconds { 200 });
        REQUIRE(session->composing());
        REQUIRE(app.shown->text == applied.text + u8"나");
        REQUIRE(tip.commit());
        app.settle(std::chrono::milliseconds { 300 });
        REQUIRE(app.draft.text == applied.text + u8"나");
        REQUIRE(tip.terminated == 0);
    }
    SECTION("the app changes its text")
    {
        luil::text::text_edit_set_text(app.draft, u8"앱의 글", true);
        app.frame(std::chrono::milliseconds { 200 });
        REQUIRE(session->composing() == false);
        REQUIRE(app.draft.text == u8"앱의 글");
    }
    app.settle(2 * stalled_frame);
    REQUIRE(session->wait_deadline().has_value() == false);
    const std::u8string settled { app.draft.text };
    REQUIRE(tip.compose(L"끝"));
    REQUIRE(app.shown->text == settled + u8"끝");
}

// 글을 바꾸지 않은 키 뒤에 확정한 글을 앱이 받아 두었다가 적용한다. 키의 답과 함께 처리된 것으로 보여도 뒤늦은 글은 그 확정의 답이다.
TEST_CASE("Syllables typed after a key all land when the app applies the commits later", "[win32][tsf][unanswered-key]")
{
    const com_scope com {};
    if (com.ready() == false)
        SKIP("COM apartment initialization failed.");
    ticketed_app app {};
    const std::unique_ptr<luil::win32::tsf_input_session> session { luil::win32::tsf_input_session::create(nullptr, app) };
    if (session == nullptr)
        SKIP("Text Services Framework is not available on this machine.");
    app.session = session.get();
    app.numbered = GENERATE(false, true);
    enum class order
    {
        together,
        together_after_a_frame,
        one_by_one,
        started_after_a_pause,
    };
    const order applied { GENERATE(order::together, order::together_after_a_frame, order::one_by_one, order::started_after_a_pause) };
    CAPTURE(app.numbered, static_cast<int>(applied));
    app.frame();
    fake_tip tip {};
    REQUIRE(tip.compose(L"말"));
    REQUIRE(tip.commit());
    app.settle();

    app.press({});
    app.holds_edits = true;
    REQUIRE(tip.compose(L"가"));
    std::u8string all { u8"말가나다" };
    if (applied == order::started_after_a_pause)
    {
        all = u8"말가나";
        REQUIRE(tip.commit());
        app.settle(std::chrono::milliseconds { 30 });
        REQUIRE(tip.compose(L"나"));
        app.settle(std::chrono::milliseconds { 100 });
    }
    else
    {
        REQUIRE(tip.commit_then_compose(L"나"));
        if (applied != order::together)
            app.settle(std::chrono::milliseconds { 30 });
        REQUIRE(tip.commit_then_compose(L"다"));
        app.settle(std::chrono::milliseconds { 60 });
    }
    REQUIRE(session->composing());

    SECTION("the app applies them")
    {
        if (applied == order::one_by_one)
        {
            app.apply_held(1);
            app.frame(std::chrono::milliseconds { 200 });
            REQUIRE(session->composing());
            REQUIRE(app.shown->text == all);
        }
        app.apply_held();
        app.frame(std::chrono::milliseconds { 230 });
        REQUIRE(session->composing());
        REQUIRE(app.shown->text == all);
        app.holds_edits = false;
        REQUIRE(tip.commit());
        app.settle(std::chrono::milliseconds { 300 });
        REQUIRE(app.draft.text == all);
        REQUIRE(tip.terminated == 0);
    }
    SECTION("the app changes its text")
    {
        // 확정을 얹은 글이 아니다. 답을 모르는 키가 앞에 있었어도 그 답은 이미 왔다.
        luil::text::text_edit_set_text(app.draft, u8"앱의 글", true);
        app.frame(std::chrono::milliseconds { 200 });
        REQUIRE(session->composing() == false);
        REQUIRE(app.draft.text == u8"앱의 글");
    }
    app.settle(2 * stalled_frame);
    REQUIRE(session->wait_deadline().has_value() == false);
    const std::u8string settled { app.draft.text };
    REQUIRE(tip.compose(L"끝"));
    REQUIRE(app.shown->text == settled + u8"끝");
}

// 번호를 돌려주던 초안에서 앱이 확정을 처리하고도 글과 번호를 옮기지 않았다. 버렸는지 미뤘는지 모르므로 이어 친 음절은 앱의 글 위에
// 서야 한다. 보낸 글을 바탕으로 실으면 앱이 거절한다.
TEST_CASE("Syllables typed after a numbered draft dropped a commit all land", "[win32][tsf][unanswered-key]")
{
    const com_scope com {};
    if (com.ready() == false)
        SKIP("COM apartment initialization failed.");
    ticketed_app app {};
    const std::unique_ptr<luil::win32::tsf_input_session> session { luil::win32::tsf_input_session::create(nullptr, app) };
    if (session == nullptr)
        SKIP("Text Services Framework is not available on this machine.");
    app.session = session.get();
    app.frame();
    fake_tip tip {};
    REQUIRE(tip.compose(L"말"));
    REQUIRE(tip.commit());
    app.settle();
    REQUIRE(app.draft.applied_sequence != 0);
    const luil::text::text_edit_state before { app.draft };
    REQUIRE(tip.compose(L"가"));
    const bool started { GENERATE(false, true) };
    CAPTURE(started);
    if (started)
        REQUIRE(tip.commit_then_compose(L"나"));
    else
        REQUIRE(tip.commit());
    app.handle();
    const luil::text::text_edit_state applied { std::exchange(app.draft, before) };
    app.frame(std::chrono::milliseconds { 30 });
    if (started == false)
        REQUIRE(tip.compose(L"나"));
    app.frame(std::chrono::milliseconds { 100 });
    REQUIRE(session->composing());

    SECTION("the app dropped it")
    {
        REQUIRE(tip.commit_then_compose(L"다"));
        app.settle(std::chrono::milliseconds { 200 });
        REQUIRE(session->composing());
        REQUIRE(app.shown->text == u8"말나다");
        REQUIRE(tip.commit());
        app.settle(std::chrono::milliseconds { 300 });
        REQUIRE(app.draft.text == u8"말나다");
        REQUIRE(tip.terminated == 0);
    }
    SECTION("the app applies it later")
    {
        app.draft = applied;
        app.frame(std::chrono::milliseconds { 300 });
        REQUIRE(session->composing());
        REQUIRE(app.shown->text == u8"말가나");
        REQUIRE(tip.commit());
        app.settle(std::chrono::milliseconds { 400 });
        REQUIRE(app.draft.text == u8"말가나");
        REQUIRE(tip.terminated == 0);
    }
    SECTION("the app changes its text")
    {
        luil::text::text_edit_set_text(app.draft, u8"앱의 글", true);
        app.settle(std::chrono::milliseconds { 200 });
        REQUIRE(session->composing() == false);
        REQUIRE(app.draft.text == u8"앱의 글");
    }
    SECTION("the wait ends")
    {
        REQUIRE(session->wait_deadline().has_value());
        app.settle(stalled_frame);
        REQUIRE(session->composing() == false);
        REQUIRE(app.draft.text == u8"말");
    }
    app.settle(2 * stalled_frame);
    REQUIRE(session->wait_deadline().has_value() == false);
    const std::u8string settled { app.draft.text };
    REQUIRE(tip.compose(L"끝"));
    REQUIRE(app.shown->text == settled + u8"끝");
}

// 앱이 확정을 이어서 버려도 기다림은 마지막 것을 처리한 때부터 한도까지다. 확정마다 더해지지 않는다.
TEST_CASE("The wait for several commits the app dropped ends with the last one", "[win32][tsf][unanswered-key]")
{
    const com_scope com {};
    if (com.ready() == false)
        SKIP("COM apartment initialization failed.");
    const tsf_keeper keeper {};
    if (keeper.session == nullptr)
        SKIP("Text Services Framework is not available on this machine.");
    for (const auto& [numbered, composing] : { std::pair { false, false }, std::pair { false, true }, std::pair { true, false }, std::pair { true, true } })
    {
        CAPTURE(numbered, composing);
        ticketed_app app {};
        const std::unique_ptr<luil::win32::tsf_input_session> session { luil::win32::tsf_input_session::create(nullptr, app) };
        REQUIRE(session != nullptr);
        app.session = session.get();
        app.numbered = numbered;
        app.frame();
        fake_tip tip {};
        REQUIRE(tip.compose(L"말"));
        REQUIRE(tip.commit());
        app.settle();
        // 받아 두고 끝내 적용하지 않는 앱은 버린 앱과 같다.
        app.holds_edits = true;
        std::chrono::milliseconds handled { 0 };
        for (const wchar_t* const syllable : { L"가", L"나", L"다" })
        {
            handled += std::chrono::milliseconds { 100 };
            if (session->composing() == false)
                REQUIRE(tip.compose(syllable));
            if (composing)
                REQUIRE(tip.commit_then_compose(L"끝"));
            else
                REQUIRE(tip.commit());
            app.settle(handled);
        }
        REQUIRE(session->wait_deadline().has_value());
        // 앞의 것부터 하나씩 놓는다. 한도 사이에 연결이 깨어 다시 묻는 것과 같다.
        for (const std::chrono::milliseconds before : { std::chrono::milliseconds { 200 }, std::chrono::milliseconds { 100 }, std::chrono::milliseconds { 0 } })
            app.settle(handled - before + stalled_frame);
        REQUIRE(session->wait_deadline().has_value() == false);
        REQUIRE(session->composing() == false);
        REQUIRE(app.draft.text == u8"말");
        REQUIRE(tip.compose(L"끝"));
        REQUIRE(app.shown->text == u8"말끝");
    }
}

// 버린 확정이 여럿이어도, 그 뒤에 앱이 받은 확정은 답이다. 그 글을 앱이 바꾼 것으로 읽으면 이어 친 음절이 사라진다.
TEST_CASE("Syllables typed after the app dropped commits all land", "[win32][tsf][unanswered-key]")
{
    const com_scope com {};
    if (com.ready() == false)
        SKIP("COM apartment initialization failed.");
    const tsf_keeper keeper {};
    if (keeper.session == nullptr)
        SKIP("Text Services Framework is not available on this machine.");
    for (const auto& [numbered, dropped, changes] : { std::tuple { true, 1, false }, std::tuple { true, 2, false }, std::tuple { true, 2, true }, std::tuple { false, 1, false }, std::tuple { false, 2, false }, std::tuple { false, 2, true } })
    {
        CAPTURE(numbered, dropped, changes);
        ticketed_app app {};
        const std::unique_ptr<luil::win32::tsf_input_session> session { luil::win32::tsf_input_session::create(nullptr, app) };
        REQUIRE(session != nullptr);
        app.session = session.get();
        app.numbered = numbered;
        app.frame();
        fake_tip tip {};
        REQUIRE(tip.compose(L"말"));
        REQUIRE(tip.commit());
        app.settle();
        // 받아 두고 끝내 적용하지 않는 앱은 버린 앱과 같다.
        app.holds_edits = true;
        std::chrono::milliseconds handled { 0 };
        REQUIRE(tip.compose(L"가"));
        for (int index { 0 }; index < dropped; ++index)
        {
            REQUIRE(tip.commit_then_compose(index + 1 == dropped ? L"다" : L"나"));
            app.settle(handled += std::chrono::milliseconds { 60 });
            REQUIRE(session->composing());
        }
        app.holds_edits = false;
        REQUIRE(tip.commit_then_compose(L"라"));
        if (changes)
            app.post([](luil::text::text_edit_state& state) { luil::text::text_edit_set_text(state, u8"앱의 글", true); });
        app.settle(handled += std::chrono::milliseconds { 60 });
        REQUIRE(session->composing() == (changes == false));
        if (changes)
        {
            REQUIRE(app.draft.text == u8"앱의 글");
            continue;
        }
        REQUIRE(app.shown->text == u8"말다라");
        REQUIRE(tip.commit());
        app.settle(handled);
        REQUIRE(app.draft.text == u8"말다라");
        REQUIRE(tip.terminated == 0);
        REQUIRE(session->wait_deadline().has_value() == false);
    }
}

// 번호를 돌려주지 않는 앱이 밀린 확정 둘을 함께 적용하고, 그다음 것은 다시 미룬다. 앞의 것이 늦은 답을 기다리는 채로 남으면 그다음
// 것의 늦은 답을 알아보지 못한다.
TEST_CASE("Syllables all land when an app without numbers applies held commits in batches", "[win32][tsf][unanswered-key]")
{
    const com_scope com {};
    if (com.ready() == false)
        SKIP("COM apartment initialization failed.");
    ticketed_app app {};
    const std::unique_ptr<luil::win32::tsf_input_session> session { luil::win32::tsf_input_session::create(nullptr, app) };
    if (session == nullptr)
        SKIP("Text Services Framework is not available on this machine.");
    app.session = session.get();
    app.numbered = false;
    app.frame();
    fake_tip tip {};
    REQUIRE(tip.compose(L"말"));
    REQUIRE(tip.commit());
    app.settle();
    app.holds_edits = true;
    std::u8string all { u8"말가나다라" };

    SECTION("the third commit is held behind a key and the first two")
    {
        app.press({});
        REQUIRE(tip.compose(L"가"));
        REQUIRE(tip.commit_then_compose(L"나"));
        REQUIRE(tip.commit_then_compose(L"다"));
        app.input();
        app.report();
        app.frame();
        REQUIRE(tip.commit_then_compose(L"라"));
        app.handle();
        app.apply_held(2);
        app.frame(std::chrono::milliseconds { 30 });
        REQUIRE(session->composing());
        app.apply_held();
        app.frame(std::chrono::milliseconds { 60 });
        REQUIRE(session->composing());
    }
    SECTION("the first ones land while nothing is composed")
    {
        all = u8"말가나다라마";
        REQUIRE(tip.compose(L"가"));
        REQUIRE(tip.commit_then_compose(L"나"));
        app.settle(std::chrono::milliseconds { 30 });
        REQUIRE(tip.commit_then_compose(L"다"));
        REQUIRE(tip.commit());
        app.handle();
        app.apply_held();
        app.frame(std::chrono::milliseconds { 60 });
        REQUIRE(tip.compose(L"라"));
        REQUIRE(tip.commit());
        app.settle(std::chrono::milliseconds { 90 });
        REQUIRE(tip.compose(L"마"));
        app.apply_held();
        app.frame(std::chrono::milliseconds { 120 });
        REQUIRE(session->composing());
    }
    REQUIRE(app.shown->text == all);
    app.holds_edits = false;
    REQUIRE(tip.commit());
    app.settle(std::chrono::milliseconds { 150 });
    REQUIRE(app.draft.text == all);
    REQUIRE(tip.terminated == 0);
}

// 글자의 답도 표로 안다. 앱이 답하는 데 걸린 시간보다 늦어도 다음 음절이 그 글자를 잃지 않는다.
TEST_CASE("A syllable after a slow space keeps its place", "[win32][tsf][unanswered-key]")
{
    const com_scope com {};
    if (com.ready() == false)
        SKIP("COM apartment initialization failed.");
    ticketed_app app {};
    const std::unique_ptr<luil::win32::tsf_input_session> session { luil::win32::tsf_input_session::create(nullptr, app) };
    if (session == nullptr)
        SKIP("Text Services Framework is not available on this machine.");
    app.session = session.get();
    app.frame();
    fake_tip tip {};
    REQUIRE(tip.compose(L"가"));
    REQUIRE(tip.commit());
    app.settle();
    const bool dropped { GENERATE(false, true) };
    if (dropped)
        app.filter = [](const std::u8string_view text) { return text == u8" " ? std::u8string {} : std::u8string { text }; };
    app.type(U' ');
    app.input();
    app.report();
    app.frame(stalled_frame);
    REQUIRE(tip.compose(L"나"));
    REQUIRE(app.shown->text == u8"가 나");
    app.settle();
    REQUIRE(session->composing());
    REQUIRE(app.shown->text == (dropped ? u8"가나" : u8"가 나"));
    REQUIRE(tip.commit_then_compose(L"다"));
    app.settle();
    REQUIRE(tip.commit());
    app.settle();
    REQUIRE(app.draft.text == (dropped ? u8"가나다" : u8"가 나다"));
}

// 필터 없이 앱의 처리 함수가 글자를 버리면 초안에 그 흔적이 없다. 버린 글자를 담은 바탕으로 확정하면 음절마다 거절된다.
TEST_CASE("Syllables typed after a character the app handler drops all land", "[win32][tsf][unanswered-key][dropped-character]")
{
    const com_scope com {};
    if (com.ready() == false)
        SKIP("COM apartment initialization failed.");
    ticketed_app app {};
    const std::unique_ptr<luil::win32::tsf_input_session> session { luil::win32::tsf_input_session::create(nullptr, app) };
    if (session == nullptr)
        SKIP("Text Services Framework is not available on this machine.");
    app.session = session.get();
    app.refused = u8" ";
    app.frame();
    fake_tip tip {};
    REQUIRE(tip.compose(L"가"));
    REQUIRE(tip.commit());
    // 번호를 돌려준 적이 있는 초안과 처음 치는 초안이다.
    if (GENERATE(false, true))
        app.settle();
    app.type(U' ');

    SECTION("the app is quicker than the next syllable")
    {
        app.settle();
        REQUIRE(tip.compose(L"나"));
        app.settle();
        REQUIRE(tip.commit_then_compose(L"다"));
        app.settle();
        REQUIRE(tip.commit_then_compose(L"라"));
        app.settle();
    }
    SECTION("the next syllable starts before the app handles the character")
    {
        REQUIRE(tip.compose(L"나"));
        app.settle(stalled_frame);
        REQUIRE(tip.commit_then_compose(L"다"));
        app.settle();
        REQUIRE(tip.commit_then_compose(L"라"));
        app.settle();
    }
    SECTION("the app is a syllable behind")
    {
        REQUIRE(tip.compose(L"나"));
        app.input();
        app.report();
        REQUIRE(tip.commit_then_compose(L"다"));
        app.settle();
        REQUIRE(tip.commit_then_compose(L"라"));
        app.frame(stalled_frame);
        app.settle();
    }
    SECTION("the app handles everything at the end")
    {
        REQUIRE(tip.compose(L"나"));
        app.frame(stalled_frame);
        REQUIRE(tip.commit_then_compose(L"다"));
        app.frame(stalled_frame);
        REQUIRE(tip.commit_then_compose(L"라"));
        app.input();
        app.report();
        for (int step { 0 }; app.idle() == false; ++step)
        {
            REQUIRE(step < 1000);
            app.handle(1);
            app.frame();
            REQUIRE(session->composing());
        }
    }
    REQUIRE(session->composing());
    REQUIRE(app.shown->text == u8"가나다라");
    REQUIRE(tip.commit());
    app.settle();
    REQUIRE(app.draft.text == u8"가나다라");
    REQUIRE(tip.terminated == 0);
}

// 입력기의 문서에서는 고른 글이 그대로인 것과 같은 글을 다시 친 것이 똑같이 보인다. 쓴 것만 앱의 caret에 넣는다.
TEST_CASE("Selected text is added again only when it was typed again", "[win32][tsf][unanswered-key]")
{
    const com_scope com {};
    if (com.ready() == false)
        SKIP("COM apartment initialization failed.");
    ticketed_app app {};
    const std::unique_ptr<luil::win32::tsf_input_session> session { luil::win32::tsf_input_session::create(nullptr, app) };
    if (session == nullptr)
        SKIP("Text Services Framework is not available on this machine.");
    app.session = session.get();
    app.draft.text = u8"가나";
    app.draft.caret = 6;
    app.draft.anchor = 0;
    app.frame();

    SECTION("a composition that wrote nothing")
    {
        app.press(app.edit(luil::text::text_edit_command::move_right));
        app.input();
        luil::win32::start_session_composition_for_test(*session);
        session->commit_composition();
        app.settle();
        app.settle();
        REQUIRE(app.draft.text == u8"가나");
    }
    SECTION("a composition that wrote nothing is shown over the answer once")
    {
        app.press(app.edit(luil::text::text_edit_command::move_right));
        luil::win32::start_session_composition_for_test(*session);
        app.settle();
        REQUIRE(session->composing());
        REQUIRE(app.shown.has_value());
        REQUIRE(app.shown->text == u8"가나");
        REQUIRE(app.shown->caret == 6);
        session->commit_composition();
        app.settle();
        REQUIRE(app.draft.text == u8"가나");
    }
    SECTION("the same text typed after a key deleted it")
    {
        fake_tip tip {};
        app.press(app.edit(luil::text::text_edit_command::delete_forward));
        app.input();
        REQUIRE(tip.compose(L"가나"));
        REQUIRE(tip.commit());
        app.settle();
        app.settle();
        REQUIRE(app.draft.text == u8"가나");
        REQUIRE(app.draft.caret == 6);
    }
}

// 비운 조합의 확정은 글을 바꾸지 않아 앱이 처리하기 전에도 답이 온 것처럼 보인다. 뒤늦게 온 그 번호를 새 초안으로 읽지 않는다.
TEST_CASE("An emptied composition does not cost the syllables typed after it", "[win32][tsf][unanswered-key]")
{
    const com_scope com {};
    if (com.ready() == false)
        SKIP("COM apartment initialization failed.");
    ticketed_app app {};
    const std::unique_ptr<luil::win32::tsf_input_session> session { luil::win32::tsf_input_session::create(nullptr, app) };
    if (session == nullptr)
        SKIP("Text Services Framework is not available on this machine.");
    app.session = session.get();
    app.frame();
    fake_tip tip {};
    REQUIRE(tip.compose(L"가"));
    REQUIRE(tip.compose(L""));
    REQUIRE(tip.commit());
    app.frame();
    REQUIRE(tip.compose(L"나"));
    REQUIRE(tip.commit_then_compose(L"다"));
    for (int step { 0 }; app.idle() == false; ++step)
    {
        REQUIRE(step < 1000);
        app.handle(1);
        app.frame();
        REQUIRE(session->composing());
    }
    REQUIRE(tip.commit());
    app.settle();
    REQUIRE(app.draft.text == u8"나다");
}

// 이미 있는 글을 다시 조합하는 재변환은 그 글이 있는 자리에 매여 있다. 글이 바뀌면 옮기지 않고 버린다.
TEST_CASE("A reconversion is not moved onto the answer of a key", "[win32][tsf][unanswered-key]")
{
    const com_scope com {};
    if (com.ready() == false)
        SKIP("COM apartment initialization failed.");
    ticketed_app app {};
    const std::unique_ptr<luil::win32::tsf_input_session> session { luil::win32::tsf_input_session::create(nullptr, app) };
    if (session == nullptr)
        SKIP("Text Services Framework is not available on this machine.");
    app.session = session.get();
    app.draft.text = u8"한자";
    app.draft.caret = 6;
    app.draft.anchor = 6;
    app.frame();
    fake_tip tip {};
    const bool answered_first { GENERATE(false, true) };
    app.press(app.edit(luil::text::text_edit_command::insert, u8"\n"));
    REQUIRE(tip.reconvert(0, 2, L"漢字"));
    if (answered_first)
    {
        app.settle();
        REQUIRE(session->composing() == false);
    }
    else
    {
        app.input();
        REQUIRE(tip.commit());
    }
    app.settle();
    app.settle();
    REQUIRE(app.draft.text == u8"한자\n");
}

// 고른 글의 재변환도 그 글에 매여 있다. 키가 선택을 풀면 바꾼 글을 앱의 caret에 덧붙이지 않고 버린다.
TEST_CASE("A reconversion of the selected text is never added next to it", "[win32][tsf][unanswered-key]")
{
    const com_scope com {};
    if (com.ready() == false)
        SKIP("COM apartment initialization failed.");
    ticketed_app app {};
    const std::unique_ptr<luil::win32::tsf_input_session> session { luil::win32::tsf_input_session::create(nullptr, app) };
    if (session == nullptr)
        SKIP("Text Services Framework is not available on this machine.");
    app.session = session.get();
    app.draft.text = u8"한자";
    app.draft.caret = 6;
    app.draft.anchor = 0;
    app.frame();
    fake_tip tip {};
    using luil::text::text_edit_command;

    SECTION("the arrow is answered first")
    {
        app.press(app.edit(text_edit_command::move_right));
        REQUIRE(tip.reconvert(0, 2, L"漢字"));
        app.settle();
        REQUIRE(session->composing() == false);
        REQUIRE(tip.terminated == 1);
        REQUIRE(app.shown.has_value() == false);
        app.settle();
        REQUIRE(app.draft.text == u8"한자");
    }
    SECTION("the commit reaches the app after the arrow")
    {
        // 글은 그대로다. 바탕이 맞으므로 원래 글을 바꾼다.
        app.press(app.edit(text_edit_command::move_right));
        app.input();
        REQUIRE(tip.reconvert(0, 2, L"漢字"));
        REQUIRE(tip.commit());
        app.settle();
        app.settle();
        REQUIRE(app.draft.text == u8"漢字");
    }
    SECTION("a syllable typed over the selection still moves")
    {
        app.press(app.edit(text_edit_command::move_right));
        REQUIRE(tip.compose(L"나"));
        app.settle();
        REQUIRE(session->composing());
        REQUIRE(tip.commit());
        app.settle();
        REQUIRE(app.draft.text == u8"한자나");
    }
}

// 고른 글의 일부만 다시 조합해 확정하면 입력기의 caret은 그 글의 가운데에 남는다. 거기서 이어 친 음절도 남는다.
TEST_CASE("A syllable after a partly reconverted selection survives the answer of a key", "[win32][tsf][unanswered-key]")
{
    const com_scope com {};
    if (com.ready() == false)
        SKIP("COM apartment initialization failed.");
    ticketed_app app {};
    const std::unique_ptr<luil::win32::tsf_input_session> session { luil::win32::tsf_input_session::create(nullptr, app) };
    if (session == nullptr)
        SKIP("Text Services Framework is not available on this machine.");
    app.session = session.get();
    app.draft.text = u8"한자";
    app.draft.caret = 6;
    app.draft.anchor = 0;
    app.frame();
    fake_tip tip {};
    app.press(app.edit(luil::text::text_edit_command::insert, u8"\n"));
    REQUIRE(tip.reconvert(0, 1, L"漢"));
    REQUIRE(tip.commit());
    app.handle();
    REQUIRE(tip.compose(L"나"));
    app.settle();
    REQUIRE(session->composing());
    REQUIRE(tip.terminated == 0);
    REQUIRE(tip.commit());
    app.settle();
    app.settle();
    // 키는 입력기의 caret이 있던 자리에서 줄을 나눴다.
    REQUIRE(app.draft.text == u8"漢\n나자");
}

// 후보 창이 조합 밖의 글을 물어도 앱의 화면에서 그 글이 있는 자리를 답한다.
TEST_CASE("The IME finds the text around a moved composition", "[win32][tsf][unanswered-key]")
{
    const com_scope com {};
    if (com.ready() == false)
        SKIP("COM apartment initialization failed.");
    ticketed_app app {};
    const std::unique_ptr<luil::win32::tsf_input_session> session { luil::win32::tsf_input_session::create(nullptr, app) };
    if (session == nullptr)
        SKIP("Text Services Framework is not available on this machine.");
    app.session = session.get();
    app.draft.text = u8"하늘";
    app.draft.caret = 3;
    app.draft.anchor = 3;
    app.frame();
    fake_tip tip {};
    app.press(app.edit(luil::text::text_edit_command::insert, u8"\n"));
    REQUIRE(tip.compose(L"가"));
    app.settle();
    REQUIRE(app.shown.has_value());
    REQUIRE(app.shown->text == u8"하\n가늘");

    const auto range = [&tip](const LONG begin, const LONG end) {
        const std::optional<RECT> rect { tip.extent(begin, end) };
        REQUIRE(rect.has_value());
        return std::pair { rect->left, rect->right };
    };
    REQUIRE(range(0, 1) == std::pair<LONG, LONG> { 0, 3 });
    REQUIRE(range(1, 2) == std::pair<LONG, LONG> { 4, 7 });
    REQUIRE(range(2, 3) == std::pair<LONG, LONG> { 7, 10 });
}

// 시간으로 끝나는 기다림만 그 끝을 내놓는다. 끝난 뒤에도 내놓으면 창이 쉬지 않고 깨어난다.
TEST_CASE("Only a wait that ends by time gives its deadline", "[win32][tsf][unanswered-key]")
{
    const com_scope com {};
    if (com.ready() == false)
        SKIP("COM apartment initialization failed.");
    ticketed_app app {};
    const std::unique_ptr<luil::win32::tsf_input_session> session { luil::win32::tsf_input_session::create(nullptr, app) };
    if (session == nullptr)
        SKIP("Text Services Framework is not available on this machine.");
    app.session = session.get();
    app.frame();
    REQUIRE(session->wait_deadline().has_value() == false);
    fake_tip tip {};

    SECTION("the report of a key was lost")
    {
        app.press({});
        REQUIRE(session->wait_deadline().has_value());
        REQUIRE(tip.compose(L"가"));
        app.frame(stalled_frame);
        REQUIRE(session->composing());
        REQUIRE(session->wait_deadline().has_value() == false);
    }
    SECTION("the app has not handled the edit yet")
    {
        REQUIRE(tip.compose(L"가"));
        REQUIRE(tip.commit());
        REQUIRE(session->wait_deadline().has_value() == false);
        app.frame(stalled_frame);
        REQUIRE(session->wait_deadline().has_value() == false);
    }
    SECTION("the app dropped the edit")
    {
        app.filter = [](std::u8string_view) { return std::u8string {}; };
        app.numbered = false;
        REQUIRE(tip.compose(L"가"));
        REQUIRE(tip.commit());
        app.settle();
        REQUIRE(session->wait_deadline().has_value());
        app.frame(stalled_frame);
        REQUIRE(session->wait_deadline().has_value() == false);
    }
    SECTION("a host without tickets")
    {
        app.ticketed = false;
        REQUIRE(tip.compose(L"가"));
        REQUIRE(tip.commit());
        REQUIRE(session->wait_deadline().has_value());
        app.settle();
        REQUIRE(session->wait_deadline().has_value() == false);
        app.post([](luil::text::text_edit_state&) {});
        session->note_typed_character(U'a');
        REQUIRE(session->wait_deadline().has_value());
        app.frame(stalled_frame);
        REQUIRE(session->wait_deadline().has_value() == false);
    }
}

// 확정한 음절도 그 뒤에 누른 키도 앱에 닿기 전에 다음 음절을 친다. 음절은 키의 답이 정한 자리에 들어간다.
TEST_CASE("A syllable typed after an unanswered commit and key lands where the key points", "[win32][tsf][unanswered-key]")
{
    const com_scope com {};
    if (com.ready() == false)
        SKIP("COM apartment initialization failed.");
    ticketed_app app {};
    const std::unique_ptr<luil::win32::tsf_input_session> session { luil::win32::tsf_input_session::create(nullptr, app) };
    if (session == nullptr)
        SKIP("Text Services Framework is not available on this machine.");
    app.session = session.get();
    app.frame();
    using luil::text::text_edit_command;
    struct expectation
    {
        text_edit_command key;
        std::u8string_view text;
    };
    // 왼쪽 화살표는 확정한 음절 앞으로 가고, 전체 선택은 그 음절을 고른다.
    const auto expected { GENERATE(expectation { text_edit_command::move_left, u8"가하" }, expectation { text_edit_command::select_all, u8"가" }) };
    CAPTURE(static_cast<int>(expected.key));

    fake_tip tip {};
    REQUIRE(tip.compose(L"하"));
    REQUIRE(tip.commit());
    app.press(app.edit(expected.key));
    REQUIRE(tip.compose(L"가"));
    app.settle();
    REQUIRE(session->composing());
    REQUIRE(app.shown.has_value());
    REQUIRE(app.shown->text == expected.text);
    REQUIRE(tip.commit());
    app.settle();
    REQUIRE(app.draft.text == expected.text);
    REQUIRE(tip.terminated == 0);
}

// 멈춘 앱에 글자를 많이 치고 이어 친 음절이다. 기억하는 입력의 수를 넘어도 글자와 음절이 모두 남는다.
TEST_CASE("Syllables typed after many unanswered characters all land", "[win32][tsf][unanswered-key]")
{
    const com_scope com {};
    if (com.ready() == false)
        SKIP("COM apartment initialization failed.");
    ticketed_app app {};
    const std::unique_ptr<luil::win32::tsf_input_session> session { luil::win32::tsf_input_session::create(nullptr, app) };
    if (session == nullptr)
        SKIP("Text Services Framework is not available on this machine.");
    app.session = session.get();
    const std::u8string typed(40, u8'a');
    const auto type_forty = [&app, &session] {
        for (int count { 0 }; count < 40; ++count)
        {
            if (app.ticketed)
                app.type(U'a');
            else
            {
                app.post(app.edit(luil::text::text_edit_command::insert, u8"a"));
                session->note_typed_character(U'a');
            }
        }
        app.input();
    };
    fake_tip tip {};

    SECTION("the answers come together")
    {
        app.ticketed = GENERATE(true, false);
        CAPTURE(app.ticketed);
        app.frame();
        type_forty();
        REQUIRE(tip.compose(L"가"));
        REQUIRE(tip.commit_then_compose(L"나"));
        app.settle();
        REQUIRE(session->composing());
    }
    SECTION("the answers come between the syllables")
    {
        app.ticketed = GENERATE(true, false);
        CAPTURE(app.ticketed);
        app.frame();
        type_forty();
        REQUIRE(tip.compose(L"가"));
        app.settle();
        REQUIRE(session->composing());
        REQUIRE(tip.commit_then_compose(L"나"));
        app.settle();
        REQUIRE(session->composing());
    }
    SECTION("the answers come one by one")
    {
        app.ticketed = GENERATE(true, false);
        CAPTURE(app.ticketed);
        app.frame();
        type_forty();
        REQUIRE(tip.compose(L"가"));
        REQUIRE(tip.commit_then_compose(L"나"));
        app.report();
        for (int step { 0 }; app.idle() == false; ++step)
        {
            REQUIRE(step < 1000);
            app.handle(1);
            app.frame();
            REQUIRE(session->composing());
            REQUIRE(app.shown.has_value());
            REQUIRE(app.shown->text == typed + u8"가나");
        }
    }
    REQUIRE(tip.terminated == 0);
    REQUIRE(tip.commit());
    app.settle();
    app.settle();
    REQUIRE(app.draft.text == typed + u8"가나");
}

// 표를 모르는 host에서 합친 지우기의 일부만 처리한 글은 앱이 바꾼 글과 갈리지 않는다. 조합은 버려도 앱의 글은 그대로다.
TEST_CASE("A host without tickets drops the composition on a partial answer to merged backspaces", "[win32][tsf][unanswered-key]")
{
    const com_scope com {};
    if (com.ready() == false)
        SKIP("COM apartment initialization failed.");
    ticketed_app app {};
    const std::unique_ptr<luil::win32::tsf_input_session> session { luil::win32::tsf_input_session::create(nullptr, app) };
    if (session == nullptr)
        SKIP("Text Services Framework is not available on this machine.");
    app.session = session.get();
    app.ticketed = false;
    app.draft.text = std::u8string(40, u8'a');
    app.draft.caret = 40;
    app.draft.anchor = 40;
    app.frame();
    for (int count { 0 }; count < 40; ++count)
    {
        app.post(app.edit(luil::text::text_edit_command::backspace));
        session->note_typed_character(U'\b');
    }
    fake_tip tip {};
    REQUIRE(tip.compose(L"가"));
    app.handle(20);
    app.frame();
    REQUIRE(session->composing());
    app.handle(15);
    app.frame();
    REQUIRE(session->composing() == false);
    app.handle();
    app.frame();
    REQUIRE(app.draft.text.empty());
    REQUIRE(tip.compose(L"나"));
    REQUIRE(tip.commit());
    app.settle();
    REQUIRE(app.draft.text == u8"나");
}

// 키, 글자, 조합, 앱의 처리, 화면을 뒤섞는다. 씨를 고정해 언제나 같은 차례를 돈다.
TEST_CASE("Mixed keys and compositions never lose a syllable or the app text", "[win32][tsf][unanswered-key]")
{
    const com_scope com {};
    if (com.ready() == false)
        SKIP("COM apartment initialization failed.");
    const tsf_keeper keeper {};
    constexpr unsigned rounds { 60 };
    for (unsigned seed { 1 }; seed <= rounds; ++seed)
    {
        CAPTURE(seed);
        ticketed_app app {};
        const std::unique_ptr<luil::win32::tsf_input_session> session { luil::win32::tsf_input_session::create(nullptr, app) };
        if (session == nullptr)
            SKIP("Text Services Framework is not available on this machine.");
        app.session = session.get();
        app.frame();
        fake_tip tip {};
        std::mt19937 random { seed };
        const auto roll = [&random](const unsigned sides) { return static_cast<unsigned>(random() % sides); };
        using luil::text::text_edit_command;
        wchar_t next { L'가' };
        std::size_t committed { 0 };
        for (int step { 0 }; step < 40; ++step)
        {
            switch (roll(9))
            {
            case 0:
            case 1:
            {
                const std::wstring syllable(1, next++);
                if (tip.composing())
                    ++committed;
                REQUIRE((tip.composing() ? tip.commit_then_compose(syllable) : tip.compose(syllable)));
                break;
            }
            case 2:
                if (tip.composing())
                {
                    REQUIRE(tip.commit());
                    ++committed;
                }
                break;
            case 3:
            {
                // 키 앞에서 입력기는 조합을 확정한다.
                if (tip.composing())
                {
                    REQUIRE(tip.commit());
                    ++committed;
                }
                const unsigned key { roll(5) };
                if (key == 0)
                    app.press(app.edit(text_edit_command::insert, u8"\n"));
                else if (key == 1)
                    app.press_paste(app.edit(text_edit_command::insert, u8"[P]"));
                else if (key == 2)
                    app.press(app.edit(text_edit_command::move_left));
                else if (key == 3)
                    app.press(app.edit(text_edit_command::move_line_start));
                else
                    app.type(U' ');
                break;
            }
            case 4:
                app.input(1 + roll(3));
                break;
            case 5:
                app.report();
                break;
            case 6:
                app.handle(1 + roll(4));
                break;
            default:
                app.frame(std::chrono::milliseconds { roll(40) });
                break;
            }
        }
        if (tip.composing())
        {
            REQUIRE(tip.commit());
            ++committed;
        }
        REQUIRE(tip.terminated == 0);
        for (int turn { 0 }; turn < 4; ++turn)
            app.settle();
        std::size_t syllables { 0 };
        for (std::size_t at { 0 }; at < app.draft.text.size();)
        {
            const std::size_t length { static_cast<unsigned char>(app.draft.text[at]) < 0x80u ? std::size_t { 1 } : std::size_t { 3 } };
            syllables += length == 3 ? 1 : 0;
            at += length;
        }
        REQUIRE(syllables == committed);

        // 모두 가라앉았으면 입력기의 문서는 앱의 글이다. 앱이 바꾼 글은 다시 조합을 버린다.
        REQUIRE(tip.compose(L"끝"));
        app.settle();
        REQUIRE(session->composing());
        app.post([](luil::text::text_edit_state& state) { luil::text::text_edit_set_text(state, u8"앱의 글", true); });
        app.settle();
        REQUIRE(session->composing() == false);
        REQUIRE(app.draft.text == u8"앱의 글");
    }
}

namespace {
    // 실제 창에 선 여러 줄 칸 하나의 앱이다. 문을 닫아 두면 logic thread가 다음 메시지를 처리하지 못한다.
    class memo_driver final : public luil::logic_driver
    {
    public:
        [[nodiscard]] static luil::ui_element_id field()
        {
            return { luil::application_element_kind(0), u8"memo" };
        }

        void handle(luil::app_message message) override
        {
            if (message.get<bool>() != nullptr)
            {
                closed_.store(true);
                return;
            }
            std::unique_lock<std::mutex> lock { mutex_ };
            changed_.wait(lock, [this] { return open_; });
            if (const auto* const edit { message.get<luil::text_edit_request>() }; edit != nullptr)
            {
                if (dropping_ == false)
                    luil::apply_text_edit(draft_, *edit);
            }
            else if (auto* const shown { message.get<luil::text_composition_event>() }; shown != nullptr)
                composition_ = shown->composing ? std::optional { *shown } : std::nullopt;
        }

        [[nodiscard]] std::shared_ptr<const luil::ui_frame> make_frame() override
        {
            const std::lock_guard<std::mutex> lock { mutex_ };
            auto memo { std::make_unique<luil::text_area_element>(field(), luil::make_text_input_view(draft_, composition_, luil::text_input_target { 1 }), luil::text_area_config {}) };
            auto frame { std::make_shared<luil::ui_frame>() };
            frame->tree = std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(memo), { 0, 0, 300, 200 }, 1));
            return frame;
        }

        [[nodiscard]] luil::app_message make_close_message() override
        {
            return luil::app_message { true };
        }

        [[nodiscard]] bool shutdown_completed() const override
        {
            return closed_.load();
        }

        void open(const bool value)
        {
            {
                const std::lock_guard<std::mutex> lock { mutex_ };
                open_ = value;
            }
            changed_.notify_all();
        }

        // 받은 편집을 버리고 번호도 돌려주지 않는다.
        void drop_edits()
        {
            const std::lock_guard<std::mutex> lock { mutex_ };
            dropping_ = true;
        }

        [[nodiscard]] std::u8string text() const
        {
            const std::lock_guard<std::mutex> lock { mutex_ };
            return draft_.text;
        }

        [[nodiscard]] std::u8string shown() const
        {
            const std::lock_guard<std::mutex> lock { mutex_ };
            return composition_.has_value() ? composition_->text : std::u8string {};
        }

    private:
        mutable std::mutex mutex_ {};
        std::condition_variable changed_ {};
        bool open_ { true };
        bool dropping_ { false };
        luil::text::text_edit_state draft_ {};
        std::optional<luil::text_composition_event> composition_ {};
        std::atomic<bool> closed_ { false };
    };

    class memo_policy final : public luil::interaction_policy
    {
    public:
        [[nodiscard]] std::optional<luil::text_input_target> text_target_of(const luil::ui_element_kind kind) const override
        {
            return kind == luil::application_element_kind(0) ? std::optional { luil::text_input_target { 1 } } : std::nullopt;
        }

        [[nodiscard]] luil::input_action make_text_edit_action(const luil::text_edit_request& request) const override
        {
            return luil::app_message { request };
        }

        [[nodiscard]] luil::input_action make_text_composition_action(const luil::text_composition_event& event) const override
        {
            return luil::app_message { event };
        }
    };

    // 창의 thread에서 도는 시험의 본문이다.
    class memo_delegate final : public luil::win32::window_delegate
    {
    public:
        memo_delegate(memo_driver& driver, std::function<void(memo_delegate&, fake_tip&)> body)
            : driver_ { &driver }
            , body_ { std::move(body) }
        {
        }

        void on_native_window_created(luil::app_host&, void* const handle) override
        {
            window_ = static_cast<HWND>(handle);
        }

        void on_started(luil::app_host& host) override
        {
            // 이때는 창이 아직 보이지 않아 frame을 그리지 않는다. 메시지 루프가 돈 뒤에 본문을 부른다.
            host_ = &host;
            running_ = this;
            timer_ = SetTimer(nullptr, 0, 10, [](HWND, UINT, UINT_PTR, DWORD) {
                if (running_ != nullptr)
                    std::exchange(running_, nullptr)->run();
            });
        }

        // 메시지를 돌리며 기다린다. 때가 지나면 거짓이다.
        bool pump(const std::function<bool()>& done, const std::chrono::milliseconds limit = std::chrono::seconds { 3 })
        {
            const auto deadline { std::chrono::steady_clock::now() + limit };
            while (std::chrono::steady_clock::now() < deadline)
            {
                MSG message {};
                while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
                {
                    if (still && message.message == WM_TIMER && message.hwnd == window_ && message.wParam == update_timer)
                        continue;
                    TranslateMessage(&message);
                    DispatchMessageW(&message);
                }
                if (done())
                    return true;
                MsgWaitForMultipleObjects(0, nullptr, FALSE, 5, QS_ALLINPUT);
            }
            return done();
        }

        [[nodiscard]] HWND window() const noexcept
        {
            return window_;
        }

        [[nodiscard]] luil::app_host& host() const noexcept
        {
            return *host_;
        }

        // 참이면 때가 되어 그리는 frame(caret 깜빡임)이 없다. 깜빡임을 끈 설정과 같다.
        bool still { false };
        // 칸이 초점을 받아 본문이 돌았는가다.
        bool exercised { false };

    private:
        // 창이 다음 frame을 예고하는 타이머다.
        static constexpr WPARAM update_timer { 1 };

        void run()
        {
            KillTimer(nullptr, timer_);
            SetFocus(window_);
            SendMessageW(window_, WM_KEYDOWN, VK_TAB, 1);
            {
                fake_tip tip {};
                if (pump([this] { return host_->acquire_interaction().focused == memo_driver::field(); }))
                {
                    // 입력기 연결이 칸을 잡을 때까지 몇 frame 돈다.
                    static_cast<void>(pump([] { return false; }, std::chrono::milliseconds { 100 }));
                    exercised = true;
                    body_(*this, tip);
                }
            }
            driver_->open(true);
            host_->post_ui_command(luil::ui_command::application_exit);
        }

        memo_driver* driver_ { nullptr };
        std::function<void(memo_delegate&, fake_tip&)> body_ {};
        luil::app_host* host_ { nullptr };
        HWND window_ { nullptr };
        UINT_PTR timer_ { 0 };
        inline static memo_delegate* running_ { nullptr };
    };
}

// 실제 창의 길이다. 키 메시지에 표가 달리고, input thread의 알림과 tree의 표가 입력기 연결까지 닿는다.
TEST_CASE("A real window keeps syllables composed before the app answers a key", "[win32][window][tsf][unanswered-key][desktop]")
{
    struct window_key
    {
        const char* name;
        UINT message;
        WPARAM key;
        std::u8string_view head;
        std::u8string_view tail;
    };
    const auto key { GENERATE(window_key { "Enter", WM_KEYDOWN, VK_RETURN, u8"가\n", u8"" }, window_key { "arrow", WM_KEYDOWN, VK_LEFT, u8"", u8"가" }, window_key { "Space", WM_CHAR, L' ', u8"가 ", u8"" }) };
    CAPTURE(key.name);
    const auto around = [&key](const std::u8string_view inserted) { return std::u8string { key.head } + std::u8string { inserted } + std::u8string { key.tail }; };

    memo_driver driver {};
    memo_policy policy {};
    std::vector<std::string> steps {};
    int terminated { 0 };
    const auto type_over_the_key = [&](memo_delegate& window, fake_tip& tip) {
        const auto step = [&steps](const char* const name, const bool passed) {
            if (passed == false)
                steps.emplace_back(name);
        };
        step("first syllable", tip.compose(L"가") && tip.commit());
        step("first answer", window.pump([&] { return driver.text() == u8"가"; }));
        static_cast<void>(window.pump([] { return false; }, std::chrono::milliseconds { 100 }));

        driver.open(false);
        const std::uint64_t before { window.host().posted_app_message_ticket() };
        SendMessageW(window.window(), key.message, key.key, 1);
        // 키는 input thread를 지나 앱의 inbox에 있고, 앱은 멈춰 있다.
        step("the key reached the inbox", window.pump([&] { return window.host().posted_app_message_ticket() > before; }));
        step("syllables over the unanswered key", tip.compose(L"나") && tip.commit_then_compose(L"다"));
        static_cast<void>(window.pump([] { return false; }, std::chrono::milliseconds { 700 }));
        driver.open(true);
        step("the composition moved", window.pump([&] { return driver.shown() == around(u8"나다"); }));
        static_cast<void>(window.pump([] { return false; }, std::chrono::milliseconds { 100 }));
        step("still composing", tip.commit());
        step("the draft", window.pump([&] { return driver.text() == around(u8"나다"); }));
        terminated = tip.terminated;
    };
    memo_delegate delegate { driver, type_over_the_key };
    luil::win32::window_config config {};
    config.class_name = L"Luil.Test.UnansweredKey";
    config.renderer = luil::renderer_mode::cpu;
    REQUIRE(luil::win32::run_application_window(config, { &driver, &policy, &delegate }) == 0);
    MSG quit {};
    static_cast<void>(PeekMessageW(&quit, nullptr, WM_QUIT, WM_QUIT, PM_REMOVE));
    REQUIRE(delegate.exercised);
    REQUIRE(steps == std::vector<std::string> {});
    REQUIRE(terminated == 0);
}

// 앱이 편집을 버렸으면 한도에서 앱의 글로 돌아간다. 그때 새 frame이 오지 않아도 스스로 깨어난다.
TEST_CASE("A real window ends the wait for an answer without another frame", "[win32][window][tsf][unanswered-key][desktop]")
{
    memo_driver driver {};
    memo_policy policy {};
    std::vector<std::string> steps {};
    bool ended_early { false };
    const auto type_and_stop = [&](memo_delegate& window, fake_tip& tip) {
        const auto step = [&steps](const char* const name, const bool passed) {
            if (passed == false)
                steps.emplace_back(name);
        };
        window.still = true;
        driver.drop_edits();
        step("syllables", tip.compose(L"가") && tip.commit_then_compose(L"나"));
        // 조합이 화면에 닿고 나면 frame을 부르는 것이 없다.
        step("the composition is shown", window.pump([&] { return driver.shown() == u8"가나"; }));
        static_cast<void>(window.pump([] { return false; }, std::chrono::milliseconds { 200 }));
        ended_early = tip.terminated != 0;
        step("the wait ended", window.pump([&] { return tip.terminated == 1; }, std::chrono::milliseconds { 1500 }));
        step("the app text is shown", window.pump([&] { return driver.shown().empty(); }));
        step("the draft", driver.text().empty());
        // 시험의 입력기가 조합을 쥔 채 사라지면 창이 닫힐 때 없는 객체를 부른다.
        if (tip.composing())
            static_cast<void>(tip.commit());
    };
    memo_delegate delegate { driver, type_and_stop };
    luil::win32::window_config config {};
    config.class_name = L"Luil.Test.AnswerWait";
    config.renderer = luil::renderer_mode::cpu;
    REQUIRE(luil::win32::run_application_window(config, { &driver, &policy, &delegate }) == 0);
    MSG quit {};
    static_cast<void>(PeekMessageW(&quit, nullptr, WM_QUIT, WM_QUIT, PM_REMOVE));
    REQUIRE(delegate.exercised);
    REQUIRE(steps == std::vector<std::string> {});
    REQUIRE(ended_early == false);
}
