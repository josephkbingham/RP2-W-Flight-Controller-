#ifndef GASB_WEB_JSON_WRITER_HPP
#define GASB_WEB_JSON_WRITER_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace gasb::web {

class JsonWriter final {
public:
    JsonWriter(char* buffer, std::size_t capacity) noexcept : buffer_(buffer), capacity_(capacity) {
        if (capacity_ > 0U) {
            buffer_[0] = '\0';
        } else {
            ok_ = false;
        }
    }

    [[nodiscard]] bool BeginObject() noexcept {
        return BeginContainer('{', Container::Object);
    }
    [[nodiscard]] bool EndObject() noexcept {
        return EndContainer('}', Container::Object);
    }
    [[nodiscard]] bool BeginArray() noexcept {
        return BeginContainer('[', Container::Array);
    }
    [[nodiscard]] bool EndArray() noexcept {
        return EndContainer(']', Container::Array);
    }

    [[nodiscard]] bool Key(const char* key) noexcept {
        if (!ok_ || depth_ == 0U || stack_[depth_ - 1U].kind != Container::Object ||
            stack_[depth_ - 1U].awaiting_value) {
            return Fail();
        }
        Frame& frame = stack_[depth_ - 1U];
        if (frame.count > 0U && !AppendChar(',')) {
            return false;
        }
        if (!AppendEscaped(key) || !AppendChar(':')) {
            return false;
        }
        frame.awaiting_value = true;
        return true;
    }

    [[nodiscard]] bool String(const char* value) noexcept {
        return BeforeValue() && AppendEscaped(value) && AfterValue();
    }

    [[nodiscard]] bool Unsigned(std::uint64_t value) noexcept {
        char number[24]{};
        const int length =
            std::snprintf(number, sizeof(number), "%llu", static_cast<unsigned long long>(value));
        return length > 0 && static_cast<std::size_t>(length) < sizeof(number) && BeforeValue() &&
               Append(number, static_cast<std::size_t>(length)) && AfterValue();
    }

    [[nodiscard]] bool Signed(std::int64_t value) noexcept {
        char number[24]{};
        const int length =
            std::snprintf(number, sizeof(number), "%lld", static_cast<long long>(value));
        return length > 0 && static_cast<std::size_t>(length) < sizeof(number) && BeforeValue() &&
               Append(number, static_cast<std::size_t>(length)) && AfterValue();
    }

    // Writes a fixed-point JSON number without floating-point formatting.
    // `scaled_value=1234, decimal_places=3` produces `1.234`.
    [[nodiscard]] bool Fixed(std::int64_t scaled_value, std::uint8_t decimal_places) noexcept {
        if (decimal_places == 0U)
            return Signed(scaled_value);
        if (decimal_places > 9U)
            return Fail();
        std::uint64_t divisor = 1U;
        for (std::uint8_t digit = 0U; digit < decimal_places; ++digit) divisor *= 10U;
        const bool negative = scaled_value < 0;
        const std::uint64_t magnitude = negative
                                            ? static_cast<std::uint64_t>(-(scaled_value + 1)) + 1U
                                            : static_cast<std::uint64_t>(scaled_value);
        const std::uint64_t whole = magnitude / divisor;
        const std::uint64_t fraction = magnitude % divisor;
        char number[40]{};
        const int length =
            std::snprintf(number, sizeof(number), negative ? "-%llu.%0*llu" : "%llu.%0*llu",
                          static_cast<unsigned long long>(whole), static_cast<int>(decimal_places),
                          static_cast<unsigned long long>(fraction));
        return length > 0 && static_cast<std::size_t>(length) < sizeof(number) && BeforeValue() &&
               Append(number, static_cast<std::size_t>(length)) && AfterValue();
    }

    [[nodiscard]] bool Boolean(bool value) noexcept {
        const char* text = value ? "true" : "false";
        return BeforeValue() && Append(text, std::strlen(text)) && AfterValue();
    }

    [[nodiscard]] bool Null() noexcept {
        return BeforeValue() && Append("null", 4U) && AfterValue();
    }

    [[nodiscard]] bool Ok() const noexcept {
        return ok_ && depth_ == 0U && root_written_;
    }
    [[nodiscard]] bool Healthy() const noexcept {
        return ok_;
    }
    [[nodiscard]] std::size_t Size() const noexcept {
        return size_;
    }
    [[nodiscard]] const char* Data() const noexcept {
        return buffer_;
    }

private:
    enum class Container : std::uint8_t { Object = 0, Array };
    struct Frame final {
        Container kind{Container::Object};
        std::size_t count{0U};
        bool awaiting_value{false};
    };

    [[nodiscard]] bool BeginContainer(char delimiter, Container kind) noexcept {
        if (depth_ >= stack_.size() || !BeforeValue() || !AppendChar(delimiter)) {
            return Fail();
        }
        stack_[depth_++] = {kind, 0U, false};
        return true;
    }

    [[nodiscard]] bool EndContainer(char delimiter, Container kind) noexcept {
        if (!ok_ || depth_ == 0U || stack_[depth_ - 1U].kind != kind ||
            stack_[depth_ - 1U].awaiting_value || !AppendChar(delimiter)) {
            return Fail();
        }
        --depth_;
        return AfterValue();
    }

    [[nodiscard]] bool BeforeValue() noexcept {
        if (!ok_) {
            return false;
        }
        if (depth_ == 0U) {
            if (root_written_) {
                return Fail();
            }
            return true;
        }
        Frame& frame = stack_[depth_ - 1U];
        if (frame.kind == Container::Object) {
            return frame.awaiting_value || Fail();
        }
        if (frame.count > 0U) {
            return AppendChar(',');
        }
        return true;
    }

    [[nodiscard]] bool AfterValue() noexcept {
        if (!ok_) {
            return false;
        }
        if (depth_ == 0U) {
            root_written_ = true;
            return true;
        }
        Frame& frame = stack_[depth_ - 1U];
        frame.awaiting_value = false;
        ++frame.count;
        return true;
    }

    [[nodiscard]] bool AppendEscaped(const char* text) noexcept {
        if (text == nullptr || !AppendChar('"')) {
            return Fail();
        }
        static constexpr char kHex[] = "0123456789abcdef";
        for (const unsigned char* cursor = reinterpret_cast<const unsigned char*>(text);
             *cursor != 0U; ++cursor) {
            const unsigned char character = *cursor;
            switch (character) {
                case '"':
                    if (!Append("\\\"", 2U))
                        return false;
                    break;
                case '\\':
                    if (!Append("\\\\", 2U))
                        return false;
                    break;
                case '\b':
                    if (!Append("\\b", 2U))
                        return false;
                    break;
                case '\f':
                    if (!Append("\\f", 2U))
                        return false;
                    break;
                case '\n':
                    if (!Append("\\n", 2U))
                        return false;
                    break;
                case '\r':
                    if (!Append("\\r", 2U))
                        return false;
                    break;
                case '\t':
                    if (!Append("\\t", 2U))
                        return false;
                    break;
                default:
                    if (character < 0x20U) {
                        const char escaped[] = {'\\',
                                                'u',
                                                '0',
                                                '0',
                                                kHex[(character >> 4U) & 0x0fU],
                                                kHex[character & 0x0fU]};
                        if (!Append(escaped, sizeof(escaped)))
                            return false;
                    } else if (!AppendChar(static_cast<char>(character))) {
                        return false;
                    }
                    break;
            }
        }
        return AppendChar('"');
    }

    [[nodiscard]] bool AppendChar(char character) noexcept {
        return Append(&character, 1U);
    }

    [[nodiscard]] bool Append(const char* text, std::size_t length) noexcept {
        if (!ok_ || length > capacity_ || size_ > capacity_ - length ||
            size_ + length >= capacity_) {
            return Fail();
        }
        std::memcpy(buffer_ + size_, text, length);
        size_ += length;
        buffer_[size_] = '\0';
        return true;
    }

    [[nodiscard]] bool Fail() noexcept {
        ok_ = false;
        return false;
    }

    char* buffer_{nullptr};
    std::size_t capacity_{0U};
    std::size_t size_{0U};
    std::array<Frame, 8U> stack_{};
    std::size_t depth_{0U};
    bool root_written_{false};
    bool ok_{true};
};

}  // namespace gasb::web

#endif
