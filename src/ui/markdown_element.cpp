#include "luil/ui/markdown_element.h"

#include "luil/text/utf8_text.h"
#include "luil/theme/ui_style.h"
#include "luil/ui/draw_primitives.h"
#include "luil/ui/font_scale.h"

#include "text/url_characters.h"
#include "ui/palette_fallback.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"
#include "include/core/SkRect.h"

#include <md4c.h>
extern "C"
{
#include <entity.h>
}

#include <algorithm>
#include <charconv>
#include <cmath>
#include <exception>
#include <limits>
#include <stdexcept>
#include <utility>

namespace luil {
    namespace {
        [[nodiscard]] std::u8string decode_entity(const std::string_view value)
        {
            if (value.size() > 3 && value[1] == '#')
            {
                unsigned codepoint { 0 };
                const bool hex { value[2] == 'x' || value[2] == 'X' };
                const auto result { std::from_chars(value.data() + (hex ? 3 : 2), value.data() + value.size() - 1, codepoint, hex ? 16 : 10) };
                if (result.ec != std::errc {} || codepoint == 0 || codepoint > 0x10ffff || (codepoint >= 0xd800 && codepoint <= 0xdfff))
                    codepoint = 0xfffd;
                return text::utf8_encode(static_cast<char32_t>(codepoint));
            }
            if (const ENTITY* const entity { entity_lookup(value.data(), value.size()) }; entity != nullptr)
            {
                auto result { text::utf8_encode(static_cast<char32_t>(entity->codepoints[0])) };
                if (entity->codepoints[1] != 0)
                    result += text::utf8_encode(static_cast<char32_t>(entity->codepoints[1]));
                return result;
            }
            return { reinterpret_cast<const char8_t*>(value.data()), value.size() };
        }

        // 문자 참조를 푼 속성 값이다. `limit` 바이트를 넘으면 거기서 그만두고 비운다. 참조 링크는 같은 주소를 쓸 때마다
        // 다시 읽으므로, 긴 주소를 끝까지 풀지 않는다.
        [[nodiscard]] std::optional<std::u8string> attribute_text(const MD_ATTRIBUTE& attribute, const std::size_t limit)
        {
            std::u8string result {};
            for (std::size_t index { 0 }; attribute.size > 0 && attribute.substr_offsets[index] < attribute.size; ++index)
            {
                const auto start { attribute.substr_offsets[index] };
                const std::string_view part { attribute.text + start, attribute.substr_offsets[index + 1] - start };
                if (attribute.substr_types[index] == MD_TEXT_ENTITY)
                    result += decode_entity(part);
                else if (attribute.substr_types[index] == MD_TEXT_NULLCHAR)
                    result += u8"\ufffd";
                else if (part.size() <= limit)
                    result.append(reinterpret_cast<const char8_t*>(part.data()), part.size());
                else
                    return std::nullopt;
                if (result.size() > limit)
                    return std::nullopt;
            }
            return result;
        }

        struct document_builder
        {
            struct list_state
            {
                bool ordered { false };
                unsigned next { 1 };
            };
            // 열린 링크 하나다. 주소는 여기 한 번만 두고 구간을 만들 때 옮겨 담는다.
            struct link_state
            {
                std::size_t id { 0 };
                std::u8string destination {};
                // 링크가 열릴 때 블록에 있던 구간 수다. 이 링크의 구간은 그 뒤에 있다.
                std::size_t first_span { 0 };
                // 한도를 넘겨 글로 돌린 링크다.
                bool dropped { false };
            };
            // 열려 있는 강조의 수다.
            //  - md4c는 링크 주소 안의 표식과 바깥의 표식을 짝지을 수 있다. 주소 안의 것은 건너뛰므로 여는 사건 없이 닫는
            //    사건만 오거나(`[](*)*`), 닫는 사건이 오지 않는다(`*[a](*)`). 종류마다 세면 짝 없는 닫음은 셀 것이 없어
            //    지나가고, 닫히지 않은 것은 블록과 함께 끝난다.
            struct open_marks
            {
                unsigned bold { 0 };
                unsigned italic { 0 };
                unsigned code { 0 };
                unsigned strike { 0 };
            };
            markdown_limits limits {};
            std::vector<link_state> links {};
            // 구간이 담은 주소 바이트의 합이다.
            std::size_t link_bytes { 0 };
            std::vector<markdown_block> blocks {};
            std::optional<markdown_block> current {};
            std::vector<list_state> lists {};
            unsigned quotes { 0 };
            std::size_t next_link { 1 };
            std::u8string prefix {};
            open_marks marks {};
            std::exception_ptr error {};

            void finish()
            {
                if (current.has_value() && (current->text.empty() == false || current->rule))
                {
                    for (auto& span : current->spans)
                        span.end = std::min(span.end, current->text.size());
                    std::erase_if(current->spans, [](const auto& span) { return span.begin >= span.end; });
                    blocks.push_back(std::move(*current));
                }
                current.reset();
                // 강조와 링크는 블록을 넘지 않는다. 링크 하나의 구간이 두 블록에 걸치면 요소가 링크 자식을 찾지 못한다.
                marks = {};
                links.clear();
            }

            // 강조 종류의 셈이다. 서식을 바꾸지 않는 구간(그림)이면 없다.
            [[nodiscard]] unsigned* mark_of(const MD_SPANTYPE type) noexcept
            {
                switch (type)
                {
                case MD_SPAN_STRONG:
                    return &marks.bold;
                case MD_SPAN_EM:
                    return &marks.italic;
                case MD_SPAN_CODE:
                    return &marks.code;
                case MD_SPAN_DEL:
                    return &marks.strike;
                default:
                    return nullptr;
                }
            }

            void start()
            {
                if (current.has_value() == false)
                {
                    current = markdown_block { .indent = static_cast<unsigned>(lists.empty() ? 0 : lists.size() - 1), .quote = quotes > 0 };
                    current->text = std::move(prefix);
                    prefix.clear();
                }
            }

            void append(const std::u8string_view value)
            {
                start();
                if (value.empty())
                    return;
                markdown_span span {
                    .begin = current->text.size(),
                    .bold = marks.bold > 0,
                    .italic = marks.italic > 0,
                    .code = marks.code > 0,
                    .strike = marks.strike > 0,
                };
                current->text += value;
                span.end = current->text.size();
                // 글은 열린 링크 가운데 가장 안쪽의 것이다.
                link_state* const link { links.empty() ? nullptr : &links.back() };
                if (link != nullptr && link->dropped == false)
                    span.link_id = link->id;
                // 맞닿은 같은 서식은 합친다. 문자 참조와 줄마다 따로 오는 글이 구간과 주소 사본을 늘리지 않는다.
                if (current->spans.empty() == false)
                {
                    markdown_span& last { current->spans.back() };
                    if (last.end == span.begin
                        && last.bold == span.bold
                        && last.italic == span.italic
                        && last.code == span.code
                        && last.strike == span.strike
                        && last.link_id == span.link_id)
                    {
                        last.end = span.end;
                        return;
                    }
                }
                if (link != nullptr && link->dropped == false)
                {
                    if (link->destination.size() <= limits.max_total_link_bytes - link_bytes)
                    {
                        link_bytes += link->destination.size();
                        span.link = link->destination;
                    }
                    else
                    {
                        drop(*link);
                        span.link_id = 0;
                    }
                }
                current->spans.push_back(std::move(span));
            }

            // 주소 합의 상한을 넘기는 링크는 통째로 글로 돌린다. 앞 구간만 링크로 남으면 겉글의 일부만 눌린다.
            void drop(link_state& link)
            {
                for (std::size_t index { link.first_span }; index < current->spans.size(); ++index)
                {
                    markdown_span& span { current->spans[index] };
                    if (span.link_id != link.id)
                        continue;
                    link_bytes -= span.link.size();
                    span.link = std::u8string {};
                    span.link_id = 0;
                }
                link.destination = std::u8string {};
                link.dropped = true;
            }

            template<typename operation>
            int guard(operation&& work) noexcept
            {
                try
                {
                    work();
                    return 0;
                }
                catch (...)
                {
                    error = std::current_exception();
                    return -1;
                }
            }
        };

        int enter_block(const MD_BLOCKTYPE type, void* detail, void* data)
        {
            auto& builder { *static_cast<document_builder*>(data) };
            return builder.guard([&] {
                switch (type)
                {
                case MD_BLOCK_UL:
                case MD_BLOCK_OL:
                    builder.finish();
                    builder.lists.push_back({ type == MD_BLOCK_OL, type == MD_BLOCK_OL ? static_cast<MD_BLOCK_OL_DETAIL*>(detail)->start : 1 });
                    break;
                case MD_BLOCK_LI: {
                    builder.finish();
                    if (builder.lists.empty())
                        break;
                    auto& list { builder.lists.back() };
                    const auto number { std::to_string(list.next++) };
                    builder.prefix = list.ordered ? std::u8string { number.begin(), number.end() } + u8". " : u8"• ";
                    break;
                }
                case MD_BLOCK_QUOTE:
                    builder.finish();
                    ++builder.quotes;
                    break;
                case MD_BLOCK_H:
                case MD_BLOCK_P:
                case MD_BLOCK_CODE:
                case MD_BLOCK_HR:
                    builder.finish();
                    builder.start();
                    builder.current->heading = type == MD_BLOCK_H ? static_cast<MD_BLOCK_H_DETAIL*>(detail)->level : 0;
                    builder.current->code = type == MD_BLOCK_CODE;
                    builder.current->rule = type == MD_BLOCK_HR;
                    break;
                default:
                    break;
                }
            });
        }

        int leave_block(const MD_BLOCKTYPE type, void*, void* data)
        {
            auto& builder { *static_cast<document_builder*>(data) };
            return builder.guard([&] {
                if (type == MD_BLOCK_CODE && builder.current.has_value() && builder.current->text.ends_with(u8"\n"))
                    builder.current->text.pop_back();
                // 빈 목록 항목은 안쪽에 블록이 없다. 글머리표를 여기서 그 항목의 줄로 내지 않으면 다음 블록 앞에 붙는다.
                if (type == MD_BLOCK_LI && builder.prefix.empty() == false)
                    builder.start();
                if (type == MD_BLOCK_P || type == MD_BLOCK_H || type == MD_BLOCK_CODE || type == MD_BLOCK_HR || type == MD_BLOCK_LI || type == MD_BLOCK_DOC)
                    builder.finish();
                if (type == MD_BLOCK_UL || type == MD_BLOCK_OL)
                {
                    builder.finish();
                    if (builder.lists.empty() == false)
                        builder.lists.pop_back();
                }
                if (type == MD_BLOCK_QUOTE)
                {
                    builder.finish();
                    if (builder.quotes > 0)
                        --builder.quotes;
                }
            });
        }

        int enter_span(const MD_SPANTYPE type, void* detail, void* data)
        {
            auto& builder { *static_cast<document_builder*>(data) };
            return builder.guard([&] {
                if (unsigned* const open { builder.mark_of(type) }; open != nullptr)
                    ++*open;
                if (type == MD_SPAN_A)
                {
                    std::optional<std::u8string> destination { attribute_text(static_cast<MD_SPAN_A_DETAIL*>(detail)->href, builder.limits.max_link_bytes) };
                    // `open_url`이 열지 않는 글자가 든 주소는 링크로 세우지 않고 글만 남긴다.
                    if (destination.has_value() && url_has_unopenable_character(*destination))
                        destination.reset();
                    builder.links.push_back({
                        .id = builder.next_link++,
                        .destination = destination.has_value() ? std::move(*destination) : std::u8string {},
                        .first_span = builder.current.has_value() ? builder.current->spans.size() : 0,
                        .dropped = destination.has_value() == false,
                    });
                }
            });
        }

        int leave_span(const MD_SPANTYPE type, void*, void* data)
        {
            auto& builder { *static_cast<document_builder*>(data) };
            return builder.guard([&] {
                if (unsigned* const open { builder.mark_of(type) }; open != nullptr && *open > 0)
                    --*open;
                if (type == MD_SPAN_A && builder.links.empty() == false)
                    builder.links.pop_back();
            });
        }

        int append_text(const MD_TEXTTYPE type, const MD_CHAR* text, const MD_SIZE length, void* data)
        {
            auto& builder { *static_cast<document_builder*>(data) };
            return builder.guard([&] {
                if (type == MD_TEXT_ENTITY)
                    builder.append(decode_entity({ text, length }));
                else if (type == MD_TEXT_NULLCHAR)
                    builder.append(u8"\ufffd");
                else if (type == MD_TEXT_BR)
                    builder.append(u8"\n");
                else if (type == MD_TEXT_SOFTBR)
                    builder.append(u8" ");
                else
                    builder.append({ reinterpret_cast<const char8_t*>(text), length });
            });
        }

        // 블록 하나의 접근 조각이다. 화면 읽기가 문단·제목 단위로 옮겨 가는 자리일 뿐이라 그리지도 눌리지도 않는다.
        class markdown_block_part final : public ui_element
        {
        public:
            // `block`은 이 조각을 자식으로 든 요소의 것이라 조각보다 오래 산다.
            markdown_block_part(ui_element_id id, const markdown_block& block)
                : ui_element { std::move(id) }
                , block_ { &block }
            {
            }
            void place(const rect_f& box)
            {
                set_bounds(box);
            }
            void arrange(const arrange_context& context) override
            {
                set_bounds(context.slot);
            }
            void draw(draw_context&, const interaction_snapshot&) const override
            {
            }
            [[nodiscard]] access_info accessibility() const override
            {
                // id가 블록의 차례다. 앞에 블록이 끼어도 글이 그대로인 조각은 다시 읽히지 않게 한다.
                if (block_->rule)
                    return { .role = access_role::separator, .positional_id = true };
                if (block_->heading > 0)
                    return { .role = access_role::heading, .name = block_->text, .heading_level = static_cast<int>(block_->heading), .positional_id = true };
                return { .role = access_role::static_text, .name = block_->text, .positional_id = true };
            }

        private:
            const markdown_block* block_ { nullptr };
        };

        class markdown_link final : public ui_element
        {
        public:
            markdown_link(ui_element_id id, std::u8string name, const std::u8string& destination, const markdown_config& config)
                : ui_element { std::move(id) }
                , name_ { std::move(name) }
            {
                // 글 조각만 눌린다. 자리를 넓히면 링크 둘레의 글을 눌러도 열린다.
                set_hit_expandable(false);
                if (config.activate_link)
                {
                    set_cursor(ui_cursor::hand);
                    set_action(ui_trigger::left_click, [activate = config.activate_link, destination](const ui_action_context&) { return std::vector<input_action> { activate(destination) }; });
                }
                // 열 수 있는 링크는 Tab의 자리다. 초점 element의 Enter·Space가 클릭과 같은 길로 열고, 초점 테는 tree가 두른다.
                // 표시만 하는 링크는 누를 것이 없어 자리도 없다.
                set_tab_stop(config.activate_link != nullptr);
                // 보이는 글과 주소가 다를 수 있다. 앱이 툴팁을 짓지 않으면 주소를 그대로 보이고, 빈 글을 돌려주면 감춘다.
                if (std::u8string tooltip { config.link_tooltip != nullptr ? config.link_tooltip(destination) : destination }; tooltip.empty() == false)
                {
                    value_ = destination;
                    set_tooltip(std::move(tooltip));
                }
            }
            void place(std::vector<rect_f> fragments)
            {
                fragments_ = std::move(fragments);
                // 문서에 남은 조각이 없으면 Tab에서도 빼고 앞 배치에서 잡은 초점도 거둔다.
                set_visible(fragments_.empty() == false);
                rect_f box {};
                if (fragments_.empty() == false)
                {
                    box = fragments_.front();
                    for (const auto& part : fragments_)
                    {
                        const float right { std::max(box.x + box.width, part.x + part.width) };
                        const float bottom { std::max(box.y + box.height, part.y + part.height) };
                        box.x = std::min(box.x, part.x);
                        box.y = std::min(box.y, part.y);
                        box.width = right - box.x;
                        box.height = bottom - box.y;
                    }
                }
                set_bounds(box);
            }
            void arrange(const arrange_context& context) override
            {
                set_bounds(context.slot);
            }
            void draw(draw_context&, const interaction_snapshot&) const override
            {
            }
            [[nodiscard]] const ui_element* hit_test(const float x, const float y) const override
            {
                if (visible() && interactive())
                    for (const auto& part : fragments_)
                        if (part.contains(x, y))
                            return this;
                return nullptr;
            }
            [[nodiscard]] access_info accessibility() const override
            {
                return { .role = access_role::link, .name = name_, .value = value_, .mirrors_text = true };
            }

        private:
            std::u8string name_ {};
            std::u8string value_ {};
            std::vector<rect_f> fragments_ {};
        };

        [[nodiscard]] float positive(const float value, const float fallback)
        {
            return std::isfinite(value) && value > 0.0f ? value : fallback;
        }
    }

    std::vector<markdown_block> parse_markdown(const std::u8string_view text, const markdown_limits& limits)
    {
        // 한도를 넘는 글은 해석하지 않는다. 남이 보낸 글 하나로 앱이 죽지 않게 던지지 않고 원문을 보인다.
        if (text.size() > limits.max_bytes)
            return { markdown_block { .text = std::u8string { text } } };
        if (text.size() > std::numeric_limits<MD_SIZE>::max())
            throw std::length_error { "Markdown is too large" };
        document_builder builder { .limits = limits };
        const MD_PARSER parser { 0, MD_FLAG_NOHTML | MD_FLAG_STRIKETHROUGH, enter_block, leave_block, enter_span, leave_span, append_text, nullptr, nullptr };
        const int result { md_parse(reinterpret_cast<const char*>(text.data()), static_cast<MD_SIZE>(text.size()), &parser, &builder) };
        if (builder.error != nullptr)
            std::rethrow_exception(builder.error);
        if (result != 0)
            throw std::runtime_error { "Markdown parsing failed" };
        return std::move(builder.blocks);
    }

    std::size_t markdown_cache::parse_count() const
    {
        const std::lock_guard lock { mutex_ };
        return parse_count_;
    }

    std::size_t markdown_cache::block_layout_count() const
    {
        const std::lock_guard lock { mutex_ };
        return block_layout_count_;
    }

    std::size_t markdown_cache::held_block_count() const
    {
        const std::lock_guard lock { mutex_ };
        std::size_t count { 0 };
        for (const std::optional<layout_set>& slot : layouts_)
            if (slot.has_value())
                count += slot->blocks.size();
        return count;
    }

    std::shared_ptr<const std::vector<markdown_block>> markdown_element::parsed(const markdown_config& config)
    {
        if (config.cache == nullptr)
            return std::make_shared<const std::vector<markdown_block>>(parse_markdown(config.text));

        markdown_cache& cache { *config.cache };
        const std::lock_guard lock { cache.mutex_ };
        if (cache.parsed_ == nullptr || cache.text_ != config.text)
        {
            cache.parsed_ = std::make_shared<const std::vector<markdown_block>>(parse_markdown(config.text));
            cache.text_ = config.text;
            // 배치의 열쇠는 블록의 주소라 옛 블록의 배치는 다시 쓰일 수 없다. 두면 긴 옛 글이 새 글로 두 벌을 채울 때까지 남는다.
            for (std::optional<markdown_cache::layout_set>& slot : cache.layouts_)
                slot.reset();
            ++cache.parse_count_;
        }
        return cache.parsed_;
    }

    markdown_element::markdown_element(ui_element_id id, markdown_config config)
        : ui_element { std::move(id) }
        , config_ { std::move(config) }
        , blocks_ { parsed(config_) }
    {
        // draw가 문서 경계에서 자른 글은 링크의 누름과 툴팁도 받지 않는다.
        set_clip_children(true);
        config_.font_size = positive(config_.font_size, 12.0f);
        config_.line_height = positive(config_.line_height, 18.0f);
        config_.block_spacing = positive(config_.block_spacing, 8.0f);
        // 자식은 문서 순서다: 블록 조각 하나 뒤에 그 블록의 링크들이 선다.
        //  - 링크는 조각의 자식이 아니라 형제다. 글은 보조 기술에 잎이라, 안에 넣은 링크를 가리는 플랫폼이 있다.
        // 링크마다 보이는 글을 한 번에 모은다. 링크마다 구간을 다시 훑으면 링크가 많은 글에서 제곱 시간이 든다.
        struct link_source
        {
            std::u8string name {};
            const std::u8string* destination { nullptr };
        };
        std::vector<link_source> sources {};
        std::size_t link_count { 0 };
        parts_.reserve(blocks_->size());
        for (std::size_t index { 0 }; index < blocks_->size(); ++index)
        {
            const auto& block { (*blocks_)[index] };
            const auto block_number { std::to_string(index) };
            parts_.push_back(children().size());
            add_child(std::make_unique<markdown_block_part>(
                ui_element_id { this->id().kind, this->id().owner + u8"/block/" + std::u8string { block_number.begin(), block_number.end() } }, block));

            // 링크 하나의 구간은 모두 한 블록에 있다.
            const std::size_t first { children().size() };
            sources.clear();
            for (const auto& span : block.spans)
                if (span.link.empty() == false)
                {
                    const auto [entry, added] { links_.try_emplace(span.link_id, first + sources.size()) };
                    if (added)
                        sources.push_back({ {}, &span.link });
                    sources[entry->second - first].name += std::u8string_view { block.text }.substr(span.begin, span.end - span.begin);
                }
            for (auto& source : sources)
            {
                const std::u8string& destination { *source.destination };
                const auto number { std::to_string(link_count++) };
                add_child(std::make_unique<markdown_link>(
                    ui_element_id { this->id().kind, this->id().owner + u8"/link/" + std::u8string { number.begin(), number.end() } + u8":" + destination }, std::move(source.name), destination, config_));
            }
        }
    }

    markdown_cache::text_sizes markdown_element::text_sizes_at(const float scale) const noexcept
    {
        markdown_cache::text_sizes sizes {};
        sizes.font.front() = scaled_font_size(config_.font_size, scale);
        for (std::size_t heading { 1 }; heading < sizes.font.size(); ++heading)
            sizes.font[heading] = scaled_font_size(config_.font_size + static_cast<float>(sizes.font.size() - heading), scale);
        sizes.line_height = scaled_font_size(config_.line_height, scale);
        return sizes;
    }

    std::vector<markdown_element::block_layout> markdown_element::layout(const measure_context& context, const float width) const
    {
        const float scale { positive(context.scale, 1.0f) };
        const markdown_cache::text_sizes sizes { text_sizes_at(scale) };
        if (config_.cache == nullptr)
            return layout_blocks(context, width, sizes);

        const bool measured { context.measurer != nullptr };
        // 주입한 측정기는 주소가 같아도 재는 값이 바뀔 수 있어 표본 글의 폭으로 가른다.
        const markdown_cache::layout_key key {
            .blocks = blocks_,
            .width = width,
            .scale = scale,
            .sizes = sizes,
            .block_spacing = config_.block_spacing,
            .line_break = context.line_break_for(config_.line_break),
            .revision = text_layout_revision(),
            .measured = measured,
            .sample_width = measured ? (*context.measurer)(u8"Wg 0가", sizes.font.front()) : 0.0f,
        };

        markdown_cache& cache { *config_.cache };
        const std::lock_guard lock { cache.mutex_ };
        std::optional<markdown_cache::layout_set>* oldest { &cache.layouts_.front() };
        for (std::optional<markdown_cache::layout_set>& slot : cache.layouts_)
        {
            if (slot.has_value() && slot->key == key)
            {
                slot->used = ++cache.clock_;
                return slot->blocks;
            }
            if (oldest->has_value() && (slot.has_value() == false || slot->used < (*oldest)->used))
                oldest = &slot;
        }
        std::vector<block_layout> blocks { layout_blocks(context, width, sizes) };
        cache.block_layout_count_ += blocks.size();
        oldest->emplace(markdown_cache::layout_set { key, blocks, ++cache.clock_ });
        return blocks;
    }

    std::vector<markdown_element::block_layout> markdown_element::layout_blocks(const measure_context& context, const float width, const markdown_cache::text_sizes& sizes) const
    {
        const float scale { positive(context.scale, 1.0f) };
        std::vector<block_layout> result {};
        float top { 0.0f };
        for (const auto& block : *blocks_)
        {
            const float indent { (static_cast<float>(block.indent) * 14.0f + (block.quote ? 10.0f : 0.0f)) * scale };
            const float padding { block.code ? 8.0f * scale : 0.0f };
            const float size { sizes.font[std::min<std::size_t>(block.heading, sizes.font.size() - 1)] };
            text_layout_request request {
                .text = block.text,
                .font_size = size,
                .face = block.code ? text_layout_face::code : text_layout_face::ui,
                .width = std::max(1.0f, width - indent - padding * 2.0f),
                .wrap = true,
                .line_height = std::max(sizes.line_height, size * 1.5f),
                .line_break = context.line_break_for(config_.line_break),
            };
            for (const auto& span : block.spans)
                request.styles.push_back({ span.begin, span.end, span.bold || block.heading > 0, span.italic, span.code });
            auto text { context.measurer != nullptr ? make_text_layout(std::move(request), *context.measurer) : make_text_layout(std::move(request)) };
            const float height { block.rule ? 4.0f * scale : text.size().height + padding * 2.0f };
            result.push_back({ std::move(text), { indent, top, std::max(0.0f, width - indent), height }, { indent + padding, top + padding } });
            top += height + config_.block_spacing * scale;
        }
        return result;
    }

    std::optional<size_f> markdown_element::preferred_size(const measure_context& context, const float available_width) const
    {
        const float scale { positive(context.scale, 1.0f) };
        const auto measured { layout(context, std::max(1.0f, available_width) * scale) };
        const float height { measured.empty() ? 1.0f : measured.back().box.y + measured.back().box.height };
        return size_f { available_width, height / scale };
    }

    void markdown_element::arrange(const arrange_context& context)
    {
        set_bounds(context.slot);
        layouts_ = layout(context.measure(), context.slot.width);
        // 상위 스크롤 창 밖의 조각은 흘려서 볼 수 있다. 문서 자체가 잘라 낸 조각만 뺀다.
        const SkRect clip { SkRect::MakeXYWH(context.slot.x, context.slot.y, context.slot.width, context.slot.height) };
        std::vector<std::vector<rect_f>> fragments(children().size());
        for (std::size_t index { 0 }; index < blocks_->size(); ++index)
        {
            const rect_f& box { layouts_[index].box };
            static_cast<markdown_block_part*>(children()[parts_[index]].get())->place({ context.slot.x + box.x, context.slot.y + box.y, box.width, box.height });
            for (const auto& span : (*blocks_)[index].spans)
                if (span.link.empty() == false)
                {
                    const std::size_t link { links_.at(span.link_id) };
                    for (auto part : layouts_[index].text.selection_rects(span.begin, span.end))
                    {
                        part.x += context.slot.x + layouts_[index].origin.x;
                        part.y += context.slot.y + layouts_[index].origin.y;
                        if (clip.intersects(SkRect::MakeXYWH(part.x, part.y, part.width, part.height)))
                            fragments[link].push_back(part);
                    }
                }
        }
        // 조각과 링크는 markdown의 부품이라 element가 꺼지면 함께 꺼진다.
        for (const std::unique_ptr<ui_element>& child : children())
            child->set_parent_enabled(enabled());
        for (const auto& [link_id, child] : links_)
            static_cast<markdown_link*>(children()[child].get())->place(std::move(fragments[child]));

        // live region은 가장 안쪽에서 한 번 알린다. 문서가 알리면 글자 하나가 늘 때마다 문서 전체를 읽으므로, 바뀐 조각이
        // 스스로 알리게 한다. 링크의 글은 조각의 글에 들어 있어 따로 걸지 않는다.
        if (const std::optional<access_live> live { live_region() }; live.has_value())
            for (const std::size_t part : parts_)
                children()[part]->set_live_region(*live);
    }
    void markdown_element::draw(draw_context& context, const interaction_snapshot& interaction) const
    {
        const SkAutoCanvasRestore restore { &context.canvas, true };
        context.canvas.clipRect(SkRect::MakeXYWH(bounds().x, bounds().y, bounds().width, bounds().height));
        const float scale { positive(context.scale, 1.0f) };
        for (std::size_t index { 0 }; index < layouts_.size(); ++index)
        {
            const auto& block { (*blocks_)[index] };
            const auto& placed { layouts_[index] };
            const zoom_point origin { bounds().x + placed.origin.x, bounds().y + placed.origin.y };
            const rect_f box { bounds().x + placed.box.x, bounds().y + placed.box.y, placed.box.width, placed.box.height };
            // 보이지 않는 블록은 그리지 않는다. 긴 문서를 흘리면 대부분이 화면 밖이다.
            //  - 인용 줄과 글자 획은 상자를 조금 벗어난다. 줄 하나만큼 넉넉히 본다.
            const float margin { std::max(scaled_font_size(config_.line_height, scale), 10.0f * scale) };
            if (context.canvas.quickReject(SkRect::MakeXYWH(box.x - margin, box.y - margin, box.width + margin * 2.0f, box.height + margin * 2.0f)))
                continue;
            if (block.code)
                context.canvas.drawRect(SkRect::MakeXYWH(box.x, box.y, box.width, box.height), solid_paint(context.palette.input_background));
            if (block.rule || block.quote)
                context.canvas.drawRect(SkRect::MakeXYWH(block.quote ? box.x - 7.0f * scale : box.x, box.y, block.quote ? 2.0f * scale : box.width, block.rule ? scale : box.height),
                    solid_paint(context.palette.tooltip_border));
            draw_text_layout(context.canvas, placed.text, origin, solid_paint(context.palette.primary_foreground));
            for (const auto& span : block.spans)
            {
                const bool linked { span.link.empty() == false };
                const bool hovered { linked && children()[links_.at(span.link_id)]->id() == interaction.hovered };
                if (span.code || span.strike || linked)
                {
                    const auto foreground { linked ? link_color_of(context.palette) : context.palette.primary_foreground };
                    for (const auto& part : placed.text.selection_rects(span.begin, span.end))
                    {
                        if (span.code && block.code == false)
                            context.canvas.drawRect(SkRect::MakeXYWH(origin.x + part.x, origin.y + part.y, part.width, part.height), solid_paint(context.palette.input_background));
                        if (span.strike || linked)
                        {
                            const float y { origin.y + part.y + part.height * (span.strike ? 0.5f : 0.88f) };
                            context.canvas.drawRect(SkRect::MakeXYWH(origin.x + part.x, y, part.width, (hovered ? 1.5f : 1.0f) * scale), solid_paint(foreground));
                        }
                    }
                    draw_text_layout(context.canvas, placed.text, origin, solid_paint(foreground), span.begin, span.end);
                }
            }
        }
    }

    access_info markdown_element::accessibility() const
    {
        if (access_leaf() == false)
            return { .role = access_role::group, .name = access_name() };
        // 잎으로 접은 문서는 조각이 보이지 않으므로 글 전체가 이름이다.
        if (explicit_access_name().empty() == false)
            return { .role = access_role::static_text, .name = explicit_access_name() };
        std::u8string text {};
        for (const auto& block : *blocks_)
        {
            if (text.empty() == false)
                text += u8"\n";
            text += block.text;
        }
        return { .role = access_role::static_text, .name = std::move(text) };
    }

    tooltip_config make_markdown_tooltip(markdown_config config, const float width, tooltip_config appearance, std::shared_ptr<const ui_style> style)
    {
        const float measured_width { positive(width, 320.0f) };
        auto content { std::make_unique<markdown_element>(ui_element_id { ui_element_kind::root, u8"markdown-tooltip" }, std::move(config)) };
        const auto size { *content->preferred_size({ .metrics = style != nullptr ? &style->metrics : nullptr, .style = style.get() }, measured_width) };
        appearance.content = std::make_shared<const ui_tree>(make_arranged_tree(std::move(content), { 0.0f, 0.0f, size.width, size.height }, 1.0f, {}, std::move(style)));
        return appearance;
    }
}
