#include "win32/win32_tsf_input.h"

#include "luil/text/text_edit.h"
#include "luil/ui/number_input.h"

#include <imm.h>
#include <msctf.h>
#include <objbase.h>
#include <olectl.h>
#include <textstor.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <chrono>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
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
            return document;
        }

        [[nodiscard]] std::optional<RECT> text_screen_rect(const luil::win32::shadow_document&, std::size_t, std::size_t) const override
        {
            return RECT { 0, 0, 100, 20 };
        }

        void post_composition(luil::text_composition_event intent) override
        {
            compositions.push_back(std::move(intent));
        }

        void post_edit(luil::text_edit_request intent) override
        {
            edits.push_back(std::move(intent));
        }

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
        [[nodiscard]] bool edit(std::function<bool(ITfContext&, TfEditCookie)> work)
        {
            if (active_ == false)
                return false;
            ITfDocumentMgr* document { nullptr };
            if (FAILED(manager_->GetFocus(&document)) || document == nullptr)
                return false;
            const com_pointer<ITfDocumentMgr> focused { document };
            ITfContext* top { nullptr };
            if (FAILED(focused->GetTop(&top)) || top == nullptr)
                return false;
            const com_pointer<ITfContext> context { top };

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
    replace = false;
    lock();
    REQUIRE(host.edits.size() == 1u);
    selection.style.ase = TS_AE_END;
    lock();
    REQUIRE(host.edits.size() == 2u);
    REQUIRE(host.edits[1].offset == 4u);
    REQUIRE(host.edits[1].anchor == 1u);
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
