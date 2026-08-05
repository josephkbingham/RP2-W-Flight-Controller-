#ifndef GASB_WEB_HTTP_REQUEST_HPP
#define GASB_WEB_HTTP_REQUEST_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace gasb::web {

enum class HttpMethod : std::uint8_t { Get = 0, Put, Post, Delete, Unsupported };
enum class HttpParseError : std::uint8_t {
    None = 0,
    Incomplete,
    TooLarge,
    Malformed,
    UnsupportedMethod,
    InvalidPath,
};

struct HttpRequest final {
    HttpMethod method{HttpMethod::Unsupported};
    std::array<char, 96U> path{};
    bool keep_alive{false};
};

struct HttpParseResult final {
    HttpParseError error{HttpParseError::Malformed};
    HttpRequest request{};
    [[nodiscard]] explicit operator bool() const noexcept { return error == HttpParseError::None; }
};

class HttpRequestParser final {
  public:
    static constexpr std::size_t kRequestCapacity = 1024U;
    static constexpr std::size_t kRequestLineCapacity = 160U;

    [[nodiscard]] static HttpParseResult Parse(const char* data,
                                               std::size_t length) noexcept {
        HttpParseResult result{};
        if (data == nullptr || length == 0U) {
            result.error = HttpParseError::Incomplete;
            return result;
        }
        if (length >= kRequestCapacity) {
            result.error = HttpParseError::TooLarge;
            return result;
        }
        const std::size_t terminator = Find(data, length, "\r\n\r\n", 4U);
        if (terminator == kNotFound) {
            result.error = HttpParseError::Incomplete;
            return result;
        }
        const std::size_t first_line_end = Find(data, length, "\r\n", 2U);
        if (first_line_end == kNotFound || first_line_end >= kRequestLineCapacity) {
            result.error = HttpParseError::TooLarge;
            return result;
        }

        const std::size_t first_space = FindCharacter(data, first_line_end, ' ');
        if (first_space == kNotFound) {
            result.error = HttpParseError::Malformed;
            return result;
        }
        result.request.method = ParseMethod(data, first_space);
        if (result.request.method == HttpMethod::Unsupported) {
            result.error = HttpParseError::UnsupportedMethod;
            return result;
        }
        const std::size_t path_begin = first_space + 1U;
        const std::size_t second_space = FindCharacter(data + path_begin,
                                                       first_line_end - path_begin, ' ');
        if (second_space == kNotFound) {
            result.error = HttpParseError::Malformed;
            return result;
        }
        const std::size_t path_length = second_space;
        const std::size_t version_begin = path_begin + path_length + 1U;
        if (path_length == 0U || path_length >= result.request.path.size() ||
            version_begin >= first_line_end ||
            !Equals(data + version_begin, first_line_end - version_begin, "HTTP/1.1")) {
            result.error = HttpParseError::Malformed;
            return result;
        }
        if (!ValidPath(data + path_begin, path_length)) {
            result.error = HttpParseError::InvalidPath;
            return result;
        }
        std::memcpy(result.request.path.data(), data + path_begin, path_length);
        result.request.path[path_length] = '\0';

        std::size_t cursor = first_line_end + 2U;
        while (cursor < terminator) {
            const std::size_t relative_end = Find(data + cursor, terminator - cursor, "\r\n", 2U);
            const std::size_t line_end = relative_end == kNotFound ? terminator : cursor + relative_end;
            const std::size_t colon = FindCharacter(data + cursor, line_end - cursor, ':');
            if (colon == kNotFound) {
                result.error = HttpParseError::Malformed;
                return result;
            }
            const char* name = data + cursor;
            const std::size_t name_length = colon;
            const char* value = data + cursor + colon + 1U;
            std::size_t value_length = line_end - (cursor + colon + 1U);
            while (value_length > 0U && (*value == ' ' || *value == '\t')) {
                ++value;
                --value_length;
            }
            if (IEquals(name, name_length, "Connection") &&
                IEquals(value, value_length, "keep-alive")) {
                result.request.keep_alive = true;
            }
            cursor = line_end + 2U;
        }
        result.error = HttpParseError::None;
        return result;
    }

  private:
    static constexpr std::size_t kNotFound = static_cast<std::size_t>(-1);

    [[nodiscard]] static std::size_t Find(const char* data, std::size_t length,
                                          const char* needle, std::size_t needle_length) noexcept {
        if (needle_length > length) return kNotFound;
        for (std::size_t index = 0U; index <= length - needle_length; ++index) {
            if (std::memcmp(data + index, needle, needle_length) == 0) return index;
        }
        return kNotFound;
    }

    [[nodiscard]] static std::size_t FindCharacter(const char* data, std::size_t length,
                                                   char needle) noexcept {
        for (std::size_t index = 0U; index < length; ++index) {
            if (data[index] == needle) return index;
        }
        return kNotFound;
    }

    [[nodiscard]] static bool Equals(const char* data, std::size_t length,
                                     const char* expected) noexcept {
        return std::strlen(expected) == length && std::memcmp(data, expected, length) == 0;
    }

    [[nodiscard]] static char Lower(char value) noexcept {
        return value >= 'A' && value <= 'Z' ? static_cast<char>(value + ('a' - 'A')) : value;
    }

    [[nodiscard]] static bool IEquals(const char* data, std::size_t length,
                                      const char* expected) noexcept {
        if (std::strlen(expected) != length) return false;
        for (std::size_t index = 0U; index < length; ++index) {
            if (Lower(data[index]) != Lower(expected[index])) return false;
        }
        return true;
    }

    [[nodiscard]] static HttpMethod ParseMethod(const char* data, std::size_t length) noexcept {
        if (Equals(data, length, "GET")) return HttpMethod::Get;
        if (Equals(data, length, "PUT")) return HttpMethod::Put;
        if (Equals(data, length, "POST")) return HttpMethod::Post;
        if (Equals(data, length, "DELETE")) return HttpMethod::Delete;
        return HttpMethod::Unsupported;
    }

    [[nodiscard]] static bool ValidPath(const char* path, std::size_t length) noexcept {
        if (path[0] != '/') return false;
        for (std::size_t index = 0U; index < length; ++index) {
            const unsigned char value = static_cast<unsigned char>(path[index]);
            if (value < 0x21U || value > 0x7eU || path[index] == '\\') return false;
            if (index + 1U < length && path[index] == '.' && path[index + 1U] == '.') return false;
            if (index + 2U < length && path[index] == '%' && path[index + 1U] == '2' &&
                Lower(path[index + 2U]) == 'e') return false;
        }
        return true;
    }

};

}  // namespace gasb::web

#endif
