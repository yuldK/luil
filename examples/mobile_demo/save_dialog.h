#pragma once

#include "luil/app/file_dialog.h"

#include <cstdint>
#include <optional>
#include <string>
#include <utility>

namespace mobile_demo {
    enum class save_outcome
    {
        saved,
        exists,
        failed,
        cancelled,
    };

    struct confirm_save
    {
        std::uint64_t id {};
        bool replace {};
    };

    class save_dialog
    {
    public:
        bool start(const bool copy)
        {
            if (request_.has_value() || pending_.has_value())
                return false;
            auto& request { request_.emplace() };
            request.id = ++sequence_;
            request.kind = luil::file_dialog_kind::save;
            request.default_name = copy ? u8"luil-copy" : u8"luil";
            request.filters = { { u8"Text", { u8"txt" } } };
            return true;
        }

        [[nodiscard]] const std::optional<luil::file_dialog_request>& request() const noexcept
        {
            return request_;
        }

        [[nodiscard]] const luil::file_dialog_result* confirmation() const noexcept
        {
            return pending_.has_value() ? &*pending_ : nullptr;
        }

        template<typename publish_type>
        std::optional<save_outcome> selected(const luil::file_dialog_result& result, publish_type publish)
        {
            if (request_.has_value() == false || request_->id != result.id)
                return std::nullopt;
            request_.reset();
            if (result.status == luil::file_dialog_status::cancelled)
                return save_outcome::cancelled;
            if (result.status != luil::file_dialog_status::chosen || result.paths.size() != 1u || result.paths.front().ends_with(u8".txt") == false)
                return save_outcome::failed;
            const auto outcome { publish(result.paths.front(), false) };
            if (outcome == save_outcome::exists)
                pending_ = result;
            return outcome;
        }

        template<typename publish_type>
        std::optional<save_outcome> confirm(const confirm_save& answer, publish_type publish)
        {
            if (pending_.has_value() == false || pending_->id != answer.id)
                return std::nullopt;
            // 파일을 다 쓸 때까지 접근 권한을 잡는다. 뒤늦게 같은 단추가 다시 눌려도 한 번만 처리한다.
            const auto file { std::exchange(pending_, std::nullopt) };
            return answer.replace ? publish(file->paths.front(), true) : save_outcome::cancelled;
        }

        void cancel() noexcept
        {
            request_.reset();
            pending_.reset();
        }

    private:
        std::uint64_t sequence_ { 0 };
        std::optional<luil::file_dialog_request> request_ {};
        std::optional<luil::file_dialog_result> pending_ {};
    };
}
