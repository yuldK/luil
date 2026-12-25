#include "demo/images_page.h"

#include "luil/ui/dialog_elements.h"
#include "luil/ui/draw_primitives.h"
#include "luil/ui/image_decode.h"
#include "luil/ui/image_encode.h"
#include "luil/ui/layer_element.h"
#include "luil/ui/panel_element.h"
#include "luil/ui/stack_element.h"
#include "luil/ui/text_block.h"
#include "luil/ui/ui_platform.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkFont.h"
#include "include/core/SkPaint.h"
#include "include/core/SkRRect.h"
#include "include/core/SkRect.h"
#include "include/core/SkTypeface.h"
#include "include/effects/SkDashPathEffect.h"

#include "luil/generated/codicons.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <utility>
#include <vector>

namespace demo {
    namespace {
        // 두 칸은 클라이언트 영역에 **비례한다** — 창을 키우면 함께 큰다.
        // 비례만 두면 좁은 창에서 아무것도 알아볼 수 없고 아주 넓은 창에서는
        // 드롭 영역만 커지므로 위아래를 함께 묶는다 (stack의 `minimum`이 유연
        // 항목에 하는 일과 같은 뜻이다 — 어느 쪽이 나은지는 앱이 정한다).
        constexpr float drop_column_ratio { 0.34f };
        constexpr float drop_column_minimum_width { 220.0f };
        constexpr float drop_column_maximum_width { 380.0f };

        // 디코드 시점에 그림을 줄일 상한이다 (그림 자체의 픽셀).
        //
        // 미리 보기 칸이 커질 수 있는 만큼 넉넉히 잡은 상수 하나다. 칸 크기에
        // 맞춰 매번 다시 읽는 것이 더 정확하지만, 그러면 창을 끄는 동안 디스크와
        // 디코딩이 계속 돈다 — 이 데모가 보일 것이 아니다.
        constexpr int preview_pixel_limit { 1600 };
        // 가운데 장 섬네일의 상한이다.
        constexpr int thumbnail_pixel_limit { 160 };
        constexpr float thumbnail_row_height { 96.0f };
        // 데모가 흉내 내는 업로드 한도다.
        constexpr std::size_t webp_byte_limit { 200u * 1024u };
        // 클립보드 줄의 단추 폭과 줄 높이다.
        constexpr float clipboard_button_width { 120.0f };
        constexpr float clipboard_row_height { 28.0f };
        // 미리 보기 아래 상태 글의 줄 높이다 (글자 크기 1배).
        constexpr float status_height { 16.0f };

        [[nodiscard]] float clamp_width(const float value) noexcept
        {
            if (value < drop_column_minimum_width)
                return drop_column_minimum_width;
            if (value > drop_column_maximum_width)
                return drop_column_maximum_width;
            return value;
        }

        [[nodiscard]] std::u8string file_name_of(const std::u8string_view path)
        {
            const std::size_t separator { path.find_last_of(u8"/\\") };
            return std::u8string { separator == std::u8string_view::npos ? path : path.substr(separator + 1) };
        }

        [[nodiscard]] std::u8string extension_of(const std::u8string_view path)
        {
            const std::size_t dot { path.find_last_of(u8'.') };
            if (dot == std::u8string_view::npos)
                return {};
            // 디렉터리 이름의 점은 확장자가 아니다.
            const std::size_t separator { path.find_last_of(u8"/\\") };
            if (separator != std::u8string_view::npos && dot < separator)
                return {};

            std::u8string extension {};
            for (const char8_t character : path.substr(dot + 1))
                extension.push_back(character >= u8'A' && character <= u8'Z' ? static_cast<char8_t>(character - u8'A' + u8'a') : character);
            return extension;
        }

        // 확장자 목록의 한 구간을 한 줄로 잇는다.
        // 여럿을 한 줄에 넣으면 좁은 칸에서 잘려 안내가 거짓이 되므로 두 줄로 나눈다 —
        // 나누는 것은 **표시**이고 목록 자체는 여전히 한 벌이다.
        [[nodiscard]] std::u8string join_extensions(const std::size_t begin, const std::size_t end)
        {
            std::u8string joined {};
            for (std::size_t index = begin; index < end && index < image_extensions.size(); ++index)
            {
                if (joined.empty() == false)
                    joined += u8" · ";
                joined += image_extensions[index];
            }
            return joined;
        }

        // 칸 가운데에 두는 안내 글의 모양이다. 좁은 칸이나 큰 글자에서는 줄을 바꾼다.
        [[nodiscard]] luil::text_block_style centered_text(const float font_size)
        {
            return { .font = { .size = font_size }, .align = luil::text_align::center, .vertical = luil::text_vertical_align::center, .wrap = true };
        }

        // 그림 위에 얹는 이름이다. 그림이 밝든 어둡든 읽히도록 글자에 바탕색 테두리를 두른다.
        //  - 칸에 바탕을 까는 label은 그림을 가린다. 직접 그리는 글(`draw_text_block`)은 글자 둘레만 덮는다.
        //  - 테두리는 불투명하게 칠한다. 반투명이면 이웃 글자의 테두리가 겹친 자리만 짙어진다.
        class picture_caption_element final : public luil::ui_element
        {
        public:
            picture_caption_element(luil::ui_element_id id, std::u8string caption)
                : ui_element { std::move(id) }
                , caption_ { std::move(caption) }
            {
            }

            void arrange(const luil::arrange_context& context) override
            {
                set_bounds(context.slot);
            }

            void draw(luil::draw_context& context, const luil::interaction_snapshot& interaction) const override
            {
                static_cast<void>(interaction);
                const float scale { context.scale > 0.0f ? context.scale : 1.0f };
                const float padding { 10.0f * scale };
                const luil::rect_f box { bounds() };
                const luil::text_block_style style {
                    .font = { .size = 13.0f, .weight = luil::font_weight::bold },
                    .align = luil::text_align::center,
                    .vertical = luil::text_vertical_align::bottom,
                    .wrap = true,
                    .max_lines = 2,
                    .halo_color = context.palette.window_background,
                    .halo_width = 2.0f,
                };
                const luil::rect_f area { box.x + padding, box.y + padding, box.width - padding * 2.0f, box.height - padding * 2.0f };
                static_cast<void>(luil::draw_text_block(context, caption_, area, style, luil::solid_paint(context.palette.primary_foreground)));
            }

        private:
            std::u8string caption_ {};
        };

        // 파일을 받는 자리다.
        //
        // 대시 테두리는 "여기는 놓는 자리"라는 관례라 이 element가 직접 그린다.
        // 라이브러리로 올리지 않은 이유는 소비자가 이 데모 하나여서다 — 잊으면
        // 조용히 틀리는 것이 없고(수락 판정·강조 대상은 이미 라이브러리가 답한다)
        // 남는 것은 그림 하나뿐이다.
        class drop_zone_element final : public luil::ui_element
        {
        public:
            drop_zone_element(luil::ui_element_id id, std::u8string title, std::u8string hint)
                : ui_element { std::move(id) }
                , title_ { std::move(title) }
                , hint_ { std::move(hint) }
            {
            }

            void arrange(const luil::arrange_context& context) override
            {
                set_bounds(context.slot);
                const float text_width { std::max(1.0f, context.slot.width / (context.scale > 0.0f ? context.scale : 1.0f) - text_padding * 2.0f) };
                title_layout_ = luil::measure_text_block(context.measure(), title_, centered_text(title_font), text_width);
                hint_layout_ = luil::measure_text_block(context.measure(), hint_, centered_text(hint_font), text_width);
            }

            void draw(luil::draw_context& context, const luil::interaction_snapshot& interaction) const override
            {
                const float scale { context.scale > 0.0f ? context.scale : 1.0f };
                const luil::rect_f box { bounds() };
                // 지금 이 자리 위에 놓을 수 있는가.
                // 판정은 라이브러리가 이미 했다 — 수락한 대상의 id가 실려 온다.
                const bool receiving { interaction.drag.has_value() && interaction.drag->hovered_drop_target == id() };
                const float radius { 6.0f * scale };
                const SkRect shape { SkRect::MakeXYWH(box.x, box.y, box.width, box.height) };

                // 받는 동안의 바탕은 강조색이고, 평소의 hover·눌림은 공용 도우미가
                // 그린다 — 앱 element도 라이브러리와 같은 겉모습을 쓴다.
                if (receiving)
                    context.canvas.drawRRect(SkRRect::MakeRectXY(shape, radius, radius), luil::solid_paint(luil::with_alpha(context.palette.accent_soft, 0.25f)));
                else
                    luil::draw_hover_fill(context, box, id(), interaction, enabled(), 6.0f);

                SkPaint border { luil::solid_paint(receiving ? context.palette.accent : context.palette.input_border) };
                border.setStyle(SkPaint::kStroke_Style);
                border.setStrokeWidth((receiving ? 2.0f : 1.0f) * scale);
                const SkScalar intervals[2] { 6.0f * scale, 4.0f * scale };
                border.setPathEffect(SkDashPathEffect::Make({ intervals, 2 }, 0.0f));
                // 획은 경로 위에 절반씩 걸치므로 그만큼 안으로 들인다.
                // 그러지 않으면 테가 칸 밖으로 반 걸쳐 옆 자리를 침범한다.
                const float inset { border.getStrokeWidth() * 0.5f };
                context.canvas.drawRRect(SkRRect::MakeRectXY(shape.makeInset(inset, inset), radius, radius), border);

                // 글리프 한 줄 + 글 둘을 칸 가운데에 쌓는다. 글의 자리는 글자 크기와 줄 수를 따른다.
                const float glyph_height { 30.0f * scale };
                const float title_height { std::max(text_row_height(title_font, 20.0f), title_layout_.height) * scale };
                const float hint_height { std::max(text_row_height(hint_font, 18.0f), hint_layout_.height) * scale };
                const float spacing { 6.0f * scale };
                const float total { glyph_height + spacing + title_height + hint_height };
                float top { box.y + (box.height - total) * 0.5f };
                if (top < box.y)
                    top = box.y;

                const SkPaint accent_text { luil::solid_paint(receiving ? context.palette.accent : context.palette.secondary_foreground) };
                const SkFont glyph_font { sk_ref_sp(context.codicon_typeface), 24.0f * scale };
                luil::draw_centered_glyph(context.canvas, receiving ? luil::codicons::icon_cloud_upload : luil::codicons::icon_file_media,
                    { box.x, top, box.width, glyph_height }, glyph_font, accent_text);
                top += glyph_height + spacing;

                const float padding { text_padding * scale };
                const float text_x { box.x + padding };
                const float text_width { box.width - padding * 2.0f };
                static_cast<void>(luil::draw_text_block(context, title_, { text_x, top, text_width, title_height }, centered_text(title_font), luil::solid_paint(context.palette.primary_foreground), title_layout_));
                top += title_height;
                static_cast<void>(luil::draw_text_block(context, hint_, { text_x, top, text_width, hint_height }, centered_text(hint_font), accent_text, hint_layout_));
            }

        private:
            static constexpr float title_font { 12.0f };
            static constexpr float hint_font { 11.0f };
            // 글의 왼쪽과 오른쪽 여백이다 (논리 픽셀).
            static constexpr float text_padding { 12.0f };

            std::u8string title_ {};
            std::u8string hint_ {};
            luil::text_block_layout title_layout_ {};
            luil::text_block_layout hint_layout_ {};
        };
    }

    bool is_supported_image(const std::u8string_view path)
    {
        const std::u8string extension { extension_of(path) };
        for (const std::u8string_view supported : image_extensions)
            if (extension == supported)
                return true;
        return false;
    }

    bool images_page::handle(const luil::app_message& message)
    {
        if (const auto* const data { message.get<image_clipboard_data_intent>() }; data != nullptr)
        {
            paste(data->data);
            return true;
        }
        const auto* const open { message.get<image_open_intent>() };
        if (open == nullptr)
            return false;

        // 디코딩은 logic thread의 몫이다 — UI thread에서 부르면 그만큼 창이 멈춘다
        // (image_decode.h의 thread 규칙). 만들어진 그림은 불변이라 UI thread가
        // 그려도 새 동기화가 없다.
        picture_name_ = file_name_of(open->path);
        picture_error_ = {};
        // **잘린 파일도 받는다.** 사람이 끌어다 놓는 그림은 내려받다 끊긴 것이
        // 흔하고, 보는 창에서는 반쪽이라도 보이는 편이 아무것도 없는 것보다
        // 낫다 — 대신 반쪽이라는 사실을 상태 줄에 적는다. 인쇄로 넘길 원본을
        // 고르는 창이라면 기본값(통째로 거절)이 옳다 (image_decode.h).
        luil::image_decode_options options {};
        options.max_width = preview_pixel_limit;
        options.max_height = preview_pixel_limit;
        options.incomplete = luil::image_incomplete_policy::accept;
        animation_ = luil::load_animated_image_file(open->path, options, picture_error_);
        playback_ = animation_.valid() ? luil::image_playback { .started = std::chrono::steady_clock::now() } : luil::image_playback {};

        // 장 목록은 픽셀을 펴지 않는다. 가운데 장은 그 장 하나만 읽는다 — 코덱이 앞 장들을 스스로 먼저 푼다.
        //  - 오류는 미리 보기의 것만 상태 줄에 적는다. 같은 파일이라 실패하면 위에서 이미 실패했다.
        luil::image_decode_error frames_error {};
        frames_ = luil::read_image_frames_file(open->path, frames_error);
        middle_frame_ = {};
        if (frames_.durations.empty() == false)
        {
            luil::image_decode_options thumbnail {};
            thumbnail.max_width = thumbnail_pixel_limit;
            thumbnail.max_height = thumbnail_pixel_limit;
            // 섬네일은 반 평균 + Mitchell로 곱게 줄인다 — 160px로 크게 줄이는 자리라 선형 표본의 계단이 잘 보인다.
            thumbnail.downscale = luil::image_downscale::high_quality;
            middle_frame_ = luil::load_image_frame_file(open->path, frames_.durations.size() / 2, thumbnail, frames_error);
        }

        // 업로드처럼 받는 쪽이 크기를 정한 자리다. 품질을 낮춰 가다 모자라면 3/4씩 줄여 200 KB 안에 담는다.
        webp_summary_.clear();
        if (animation_.valid())
        {
            luil::webp_size_limit_options limit {};
            limit.maximum_bytes = webp_byte_limit;
            std::u8string encode_error {};
            const luil::webp_size_limit_result fitted { luil::encode_webp_within(animation_.frame_image(0), limit, encode_error) };
            if (fitted.bytes.empty())
                webp_summary_ = u8"200 KB 안의 WebP로 담지 못했다 — " + encode_error;
            else
            {
                webp_summary_ = u8"200 KB 안의 WebP: 품질 " + to_u8(fitted.quality) + u8", " + to_u8(fitted.size.width) + u8"×" + to_u8(fitted.size.height);
                webp_summary_ += u8", " + to_u8(static_cast<int>(fitted.bytes.size() / 1024u)) + u8" KB (" + to_u8(fitted.attempts) + u8"번 지었다)";
            }
        }
        return true;
    }

    std::optional<luil::clipboard_data_copy_request> images_page::make_copy_request()
    {
        if (animation_.valid() == false)
            return std::nullopt;
        luil::clipboard_data_copy_request request {};
        request.text = picture_name_;
        request.image = animation_.frame_image(0);
        // PNG는 앱이 고른다. 창 계층은 인코더를 링크하지 않아 `CF_DIBV5`만 짓는다 — 브라우저·문서 편집기는 "PNG"를 먼저 본다.
        std::u8string error {};
        request.png = luil::encode_png(request.image, error);
        if (request.png.empty())
            clipboard_copy_ = u8"그림 복사: PNG를 만들지 못해 DIB만 보냈다";
        else
            clipboard_copy_ = u8"그림 복사: 보냈다 (" + to_u8(request.image.width()) + u8"×" + to_u8(request.image.height()) + u8", PNG "
                + to_u8(static_cast<int>((request.png.size() + 1023u) / 1024u)) + u8" KB)";
        return request;
    }

    void images_page::set_clipboard_has_image(const bool has_image) noexcept
    {
        clipboard_has_image_ = has_image;
    }

    void images_page::paste(const luil::clipboard_data& data)
    {
        if (data.image_too_large)
        {
            clipboard_result_ = u8"붙여넣기 결과: 너무 큼";
            return;
        }
        if (data.image_format == luil::clipboard_image_format::none)
        {
            clipboard_result_ = u8"붙여넣기 결과: 그림 없음";
            return;
        }
        // 풀기는 logic thread의 몫이다 (decode_image_bytes와 같은 규칙). 미리 보기 칸과 같은 상한으로 줄여 받는다.
        luil::image_decode_options options {};
        options.max_width = preview_pixel_limit;
        options.max_height = preview_pixel_limit;
        luil::image_decode_error error {};
        const luil::ui_image image { luil::decode_clipboard_image(data, options, error) };
        if (image.valid() == false)
        {
            clipboard_result_ = u8"붙여넣기 결과: 풀지 못함 (" + error.message + u8")";
            return;
        }
        // 크기는 줄이기 전의 것이 아니라 받은 그림의 것이다. 상한보다 큰 그림은 줄인 크기로 적힌다.
        const std::u8string form { data.image_format == luil::clipboard_image_format::encoded ? u8"PNG" : u8"DIB" };
        clipboard_result_ = u8"붙여넣기 결과: " + to_u8(image.width()) + u8"×" + to_u8(image.height()) + u8" " + form;

        // 붙인 그림은 연 그림처럼 미리 보기 칸에 선다. 한 장짜리 움직이는 그림으로 싸서 같은 자리를 쓴다.
        const std::array<luil::ui_image, 1> frames { image };
        const std::array<std::chrono::milliseconds, 1> durations { std::chrono::milliseconds { 1000 } };
        animation_ = luil::make_animated_image(frames, durations, 1);
        playback_ = luil::image_playback { .started = std::chrono::steady_clock::now() };
        picture_name_ = u8"클립보드 그림";
        picture_error_ = {};
        frames_ = {};
        middle_frame_ = {};
        webp_summary_.clear();
    }

    std::unique_ptr<luil::ui_element> images_page::make_clipboard_row() const
    {
        luil::stack_config row_config {};
        row_config.direction = luil::stack_direction::row;
        row_config.spacing = 8.0f;
        auto row { std::make_unique<luil::stack_element>(luil::ui_element_id { kind_layout, u8"images-clipboard" }, row_config) };

        // 그림을 넣지 못하는 플랫폼이면 단추를 끈다 (`clipboard_image_copy`). 연 그림이 없어도 끈다.
        const bool can_copy { animation_.valid() && luil::current_ui_platform().capabilities.clipboard_image_copy };
        auto copy { std::make_unique<luil::text_button_element>(luil::ui_element_id { kind_image_preview, u8"clipboard-copy" }, luil::text_button_config { .text = u8"그림 복사" }) };
        copy->set_action(luil::ui_trigger::left_click, luil::make_message_action(image_clipboard_copy_intent {}));
        copy->set_enabled(can_copy);
        row->add(std::move(copy), clipboard_button_width);
        auto paste_button { std::make_unique<luil::text_button_element>(luil::ui_element_id { kind_image_preview, u8"clipboard-paste" }, luil::text_button_config { .text = u8"그림 붙여넣기" }) };
        paste_button->set_action(luil::ui_trigger::left_click, luil::make_message_action(image_clipboard_paste_intent {}));
        // 클립보드에 그림이 없다고 알려 왔으면 끈다 (`clipboard_change::has_image`). 알림이 아직 없거나 알리지 않는
        // 플랫폼이면 켜 둔다 — 눌러 보기 전에는 모른다.
        paste_button->set_enabled(clipboard_has_image_.value_or(true));
        row->add(std::move(paste_button), clipboard_button_width);

        std::u8string has_image { u8"클립보드 그림: 알림 전" };
        if (clipboard_has_image_.has_value())
            has_image = *clipboard_has_image_ ? u8"클립보드 그림: 있음" : u8"클립보드 그림: 없음";
        row->add_flexible(make_label(luil::ui_element_id { kind_text, u8"images-clipboard-has" }, has_image, 12.0f, luil::label_color_role::primary));
        return row;
    }

    std::unique_ptr<luil::ui_element> images_page::build(const float width, const float height, const float scale)
    {
        static_cast<void>(height);
        static_cast<void>(scale);

        luil::stack_config row_config {};
        row_config.direction = luil::stack_direction::row;
        row_config.spacing = 24.0f;
        auto row { std::make_unique<luil::stack_element>(luil::ui_element_id { kind_layout, u8"images-row" }, row_config) };
        row->add(make_drop_column(width), clamp_width(width * drop_column_ratio));
        // 미리 보기는 남는 자리를 다 갖는다 — 가로도 세로도 창을 따라 큰다.
        row->add_flexible(make_preview());

        luil::stack_config config {};
        config.padding = page_padding;
        auto column { std::make_unique<luil::stack_element>(luil::ui_element_id { kind_layout, u8"images" }, config) };
        add_page_header(*column, page_images, u8"images-hint", u8"그림 파일을 왼쪽 영역에 끌어다 놓거나 눌러서 고르면 오른쪽에 미리 보기가 나타난다.");
        column->add_flexible(std::move(row));
        column->add_gap(10.0f);
        column->add_fit(make_status());
        if (webp_summary_.empty() == false)
            column->add_fit(make_sentence(luil::ui_element_id { kind_text, u8"images-webp" }, webp_summary_, 11.0f, luil::label_color_role::dim, 16.0f));
        column->add_gap(10.0f);
        column->add(make_clipboard_row(), control_slot(app_metrics(), clipboard_row_height));
        column->add_gap(4.0f);
        column->add_fit(make_sentence(luil::ui_element_id { kind_text, u8"images-clipboard-result" }, clipboard_result_, 12.0f, luil::label_color_role::primary, 18.0f));
        column->add_fit(make_sentence(luil::ui_element_id { kind_text, u8"images-clipboard-copy" }, clipboard_copy_, 11.0f, luil::label_color_role::dim, 16.0f));
        return column;
    }

    std::unique_ptr<luil::ui_element> images_page::make_drop_column(const float width) const
    {
        static_cast<void>(width);

        auto zone { std::make_unique<drop_zone_element>(luil::ui_element_id { kind_image_drop }, u8"여기에 그림을 끌어다 놓는다", u8"또는 눌러서 파일을 고른다") };
        zone->set_tooltip(u8"그림 파일을 고른다");
        zone->set_cursor(luil::ui_cursor::hand);
        // 파일 dialog는 **창을 가진 thread**의 것이라 앱 메시지가 아니라
        // `app_ui_command`로 낸다. 라이브러리는 이 번호를 해석하지 않고 셸의
        // delegate에 그대로 넘긴다 (ui_events.h).
        zone->set_action(luil::ui_trigger::left_click,
            [](const luil::ui_action_context&) -> std::vector<luil::input_action> { return { luil::app_message { image_pick_intent {} } }; });

        // 밖에서 온 끌기 중 **읽을 수 있는 것만** 받는다.
        // 거절한 파일은 강조도 뜨지 않고 셸의 물러섬(토스트)이 받는다 —
        // 목록 재정렬의 `accepts`가 파일 끌기를 저절로 거절하는 것과 같은 자리다.
        luil::drop_target drop {};
        drop.accepts = [](const luil::drag_payload& payload) { return payload.files.empty() == false && is_supported_image(payload.files.front()); };
        drop.on_drop = [](const luil::drag_payload& payload, const luil::ui_action_context&) -> std::vector<luil::input_action> {
            return { luil::make_app_action(image_open_intent { payload.files.front() }) };
        };
        zone->set_drop_target(std::move(drop));

        luil::stack_config config {};
        auto column { std::make_unique<luil::stack_element>(luil::ui_element_id { kind_layout, u8"images-drop" }, config) };
        // 영역이 남는 높이를 다 갖고, 안내는 그 아래에 고정 두 줄이다.
        column->add_flexible(std::move(zone));
        column->add_gap(8.0f);
        column->add_fit(make_sentence(luil::ui_element_id { kind_text, u8"images-extensions-1" }, u8"지원 형식: " + join_extensions(0, 4), 11.0f, luil::label_color_role::dim, 16.0f));
        column->add_fit(make_sentence(luil::ui_element_id { kind_text, u8"images-extensions-2" }, join_extensions(4, image_extensions.size()), 11.0f, luil::label_color_role::dim, 16.0f));
        return column;
    }

    std::unique_ptr<luil::ui_element> images_page::make_preview() const
    {
        luil::panel_config config {};
        config.corner_radius = 6.0f;
        config.background = [](const luil::ui_color_palette& palette) { return palette.input_background; };
        auto panel { std::make_unique<luil::panel_element>(luil::ui_element_id { kind_image_preview, u8"panel" }, config) };

        luil::stack_config inner {};
        inner.padding = luil::edge_insets::all(12.0f);
        auto column { std::make_unique<luil::stack_element>(luil::ui_element_id { kind_layout, u8"images-preview" }, inner) };
        // 비율을 지켜 칸 안에 전부 들어온다 (contain). 칸이 창을 따라 커지므로
        // 미리 보기 크기도 클라이언트 영역에 비례한다.
        //  - 아직 고른 그림이 없으면 빈 이미지라 아무것도 그리지 않는다. 자리
        //    표시를 그리면 "그림이 있다"는 거짓말이 되고, 무엇을 해야 하는지는
        //    드롭 영역과 상태 줄이 이미 말한다.
        //  - 그림이 서면 칸 아래쪽에 그 이름을 얹는다. 겹침 배치라 그림의 자리는 그대로다.
        auto picture { std::make_unique<luil::layer_element>(luil::ui_element_id { kind_layout, u8"images-picture" }) };
        picture->add(std::make_unique<luil::image_element>(luil::ui_element_id { kind_image_preview, u8"image" },
            luil::image_config { .fit = luil::image_fit::contain, .description = picture_name_, .animation = animation_, .playback = playback_ }));
        if (animation_.valid())
            picture->add(std::make_unique<picture_caption_element>(luil::ui_element_id { kind_image_preview, u8"caption" }, picture_name_));
        column->add_flexible(std::move(picture));
        if (middle_frame_.valid())
        {
            luil::stack_config strip {};
            strip.direction = luil::stack_direction::row;
            strip.spacing = 12.0f;
            auto row { std::make_unique<luil::stack_element>(luil::ui_element_id { kind_layout, u8"images-middle" }, strip) };
            row->add(std::make_unique<luil::image_element>(
                         luil::ui_element_id { kind_image_preview, u8"middle" }, luil::image_config { .image = middle_frame_, .fit = luil::image_fit::contain, .description = u8"가운데 장" }),
                thumbnail_row_height);
            std::chrono::milliseconds total {};
            for (const std::chrono::milliseconds duration : frames_.durations)
                total += duration;
            const int count { static_cast<int>(frames_.durations.size()) };
            std::u8string summary { u8"가운데 장 " + to_u8(count / 2 + 1) + u8"/" + to_u8(count) };
            summary += u8" · 한 바퀴 " + to_u8(static_cast<int>(total.count())) + u8" ms (장 목록은 픽셀 없이, 이 장은 하나만 읽었다)";
            row->add_flexible(make_sentence(luil::ui_element_id { kind_text, u8"images-middle" }, summary, 11.0f, luil::label_color_role::dim, status_height));
            column->add_gap(8.0f);
            column->add(std::move(row), text_row_height(11.0f, thumbnail_row_height));
        }
        panel->set_content(std::move(column));
        return panel;
    }

    std::unique_ptr<sentence_element> images_page::make_status() const
    {
        const luil::ui_element_id id { kind_text, u8"images-status" };
        // **두 가지를 따로 묻는다.** `valid()`가 "그림이 있는가"이고
        // `error.empty()`가 "그것이 그림 전부인가"다 (image_decode.h) — 잘린 파일을
        // 받기로 한 자리에서는 그림이 서 있는데도 이유가 남는다.
        //  - 읽지 못한 파일은 조용히 비지 않는다. 라이브러리가 내는 글은 진단용
        //    영문이고, 사람에게 보일 문장은 앱이 짓는다.
        if (animation_.valid() == false)
        {
            if (picture_error_.empty())
                return make_sentence(id, u8"아직 고른 그림이 없다.", 11.0f, luil::label_color_role::dim, status_height);
            return make_sentence(id, u8"그림을 읽지 못했다 — " + picture_name_ + u8": " + picture_error_.message, 11.0f, luil::label_color_role::primary, status_height);
        }
        const std::u8string playback { animation_.animated() ? u8" 장 애니메이션으로 읽었다." : u8" 장으로 읽었다." };
        const std::u8string measured { to_u8(animation_.width()) + u8"×" + to_u8(animation_.height()) + u8" 픽셀, " + to_u8(static_cast<int>(animation_.frame_count())) };
        const std::u8string read { picture_name_ + u8" — " + measured + playback };
        // 반쪽이라는 사실은 **그림과 함께** 온다. 이 줄이 없으면 잘린 그림이
        // 화면에서 "원래 그런 그림"이 된다 — 받기로 한 대가로 앱이 지는 몫이다.
        //  - 사람에게 보일 문장을 갈래로 고른다. 진단 영문을 그대로 붙이지 않는
        //    것이 계약이고, **문장을 뒤지지 않고 `kind`를 보는 것**이 갈래가 값인
        //    이유다.
        if (picture_error_.empty() == false)
        {
            const std::u8string reason { picture_error_.kind == luil::image_decode_error_kind::incomplete_input ? u8" 다만 파일이 도중에 끝나 " : u8" 다만 " };
            return make_sentence(id, read + reason + to_u8(static_cast<int>(picture_error_.frame)) + u8"번째 장부터는 읽지 못했다.", 11.0f, luil::label_color_role::primary, status_height);
        }
        return make_sentence(id, read, 11.0f, luil::label_color_role::dim, status_height);
    }
}
