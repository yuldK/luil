#include "net/winhttp/winhttp_handle.h"

#include <utility>

namespace luil::net {
    winhttp_handle::use::use(winhttp_handle& owner, const HINTERNET handle) noexcept
        : owner_ { &owner }
        , handle_ { handle }
    {
    }

    winhttp_handle::use::use(use&& other) noexcept
        : owner_ { std::exchange(other.owner_, nullptr) }
        , handle_ { std::exchange(other.handle_, nullptr) }
    {
    }

    winhttp_handle::use::~use()
    {
        if (owner_ != nullptr)
            owner_->give_back();
    }

    HINTERNET winhttp_handle::use::get() const noexcept
    {
        return handle_;
    }

    winhttp_handle::use winhttp_handle::attach(const HINTERNET handle) noexcept
    {
        if (handle == nullptr)
            return {};

        const std::scoped_lock lock { guard_ };
        handle_ = handle;
        ++users_;
        return use { *this, handle };
    }

    winhttp_handle::use winhttp_handle::borrow() noexcept
    {
        const std::scoped_lock lock { guard_ };
        if (close_requested_ || handle_ == nullptr)
            return {};
        ++users_;
        return use { *this, handle_ };
    }

    void winhttp_handle::close() noexcept
    {
        HINTERNET taken { nullptr };
        {
            const std::scoped_lock lock { guard_ };
            close_requested_ = true;
            if (users_ == 0)
                taken = std::exchange(handle_, nullptr);
        }
        if (taken != nullptr)
            static_cast<void>(WinHttpCloseHandle(taken));
    }

    bool winhttp_handle::close_requested() const noexcept
    {
        const std::scoped_lock lock { guard_ };
        return close_requested_;
    }

    void winhttp_handle::give_back() noexcept
    {
        HINTERNET taken { nullptr };
        {
            const std::scoped_lock lock { guard_ };
            --users_;
            if (users_ == 0 && close_requested_)
                taken = std::exchange(handle_, nullptr);
        }
        if (taken != nullptr)
            static_cast<void>(WinHttpCloseHandle(taken));
    }
}
