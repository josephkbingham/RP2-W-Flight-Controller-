#ifndef GASB_GPS_NMEA_GPS_HPP
#define GASB_GPS_NMEA_GPS_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>

#include "utility/Snapshot.hpp"

namespace gasb::gps {

constexpr std::size_t kLineCapacity = 96U;
constexpr std::size_t kMaximumFields = 20U;

enum class SentenceType : std::uint8_t { None = 0U, Rmc, Gga, Other };

struct Fix final {
    std::int32_t latitude_deg_e7{0};
    std::int32_t longitude_deg_e7{0};
    std::uint32_t ground_speed_mm_s{0U};
    std::uint32_t course_mdeg{0U};
    std::uint32_t utc_time_ms{0U};
    std::int32_t altitude_mm{0};
    std::uint32_t hdop_milli{0U};
    std::uint8_t fix_quality{0U};
    std::uint8_t satellites{0U};
    bool has_rmc{false};
    bool has_gga{false};
};

struct Counters final {
    std::uint32_t bytes{0U};
    std::uint32_t lines{0U};
    std::uint32_t sentences_ok{0U};
    std::uint32_t checksum_errors{0U};
    std::uint32_t malformed{0U};
    std::uint32_t line_overflows{0U};
    std::uint32_t resyncs{0U};
    std::uint32_t rmc{0U};
    std::uint32_t gga{0U};
    std::uint32_t skipped{0U};
};

struct Status final {
    bool fix_active{false};
    std::uint64_t last_sentence_us{0U};
    SentenceType last_sentence{SentenceType::None};
};

[[nodiscard]] constexpr const char* ToString(SentenceType type) noexcept {
    switch (type) {
        case SentenceType::None:
            return "NONE";
        case SentenceType::Rmc:
            return "RMC";
        case SentenceType::Gga:
            return "GGA";
        case SentenceType::Other:
            return "OTHER";
    }
    return "UNKNOWN";
}

class IGps {
public:
    virtual ~IGps() = default;
    virtual void FeedByte(std::uint8_t byte, std::uint64_t now_us) noexcept = 0;
    [[nodiscard]] virtual Snapshot<Fix> LatestFix() const noexcept = 0;
    [[nodiscard]] virtual Counters ParserCounters() const noexcept = 0;
    [[nodiscard]] virtual Status ParserStatus() const noexcept = 0;
};

class NmeaGps final : public IGps {
public:
    void FeedByte(std::uint8_t byte, std::uint64_t now_us) noexcept override {
        Increment(counters_.bytes);
        if (byte == static_cast<std::uint8_t>('$')) {
            if (collecting_ && length_ > 1U)
                Increment(counters_.resyncs);
            collecting_ = true;
            length_ = 0U;
            line_[length_++] = '$';
            return;
        }
        if (!collecting_)
            return;
        if (byte == static_cast<std::uint8_t>('\r'))
            return;
        if (byte == static_cast<std::uint8_t>('\n')) {
            line_[length_] = '\0';
            collecting_ = false;
            Increment(counters_.lines);
            ProcessLine(now_us);
            return;
        }
        if (byte < 0x20U || byte > 0x7eU) {
            collecting_ = false;
            Increment(counters_.malformed);
            return;
        }
        if (length_ + 1U >= line_.size()) {
            collecting_ = false;
            length_ = 0U;
            Increment(counters_.line_overflows);
            return;
        }
        line_[length_++] = static_cast<char>(byte);
    }

    [[nodiscard]] Snapshot<Fix> LatestFix() const noexcept override {
        return fix_;
    }
    [[nodiscard]] Counters ParserCounters() const noexcept override {
        return counters_;
    }
    [[nodiscard]] Status ParserStatus() const noexcept override {
        return status_;
    }

private:
    enum class ParseResult : std::uint8_t { Malformed = 0U, NoFix, Fix };

    static void Increment(std::uint32_t& value) noexcept {
        if (value != std::numeric_limits<std::uint32_t>::max())
            ++value;
    }

    [[nodiscard]] static int Hex(char value) noexcept {
        if (value >= '0' && value <= '9')
            return value - '0';
        if (value >= 'A' && value <= 'F')
            return value - 'A' + 10;
        if (value >= 'a' && value <= 'f')
            return value - 'a' + 10;
        return -1;
    }

    [[nodiscard]] bool VerifyChecksum(std::size_t& star) const noexcept {
        star = 0U;
        for (std::size_t index = 1U; index < length_; ++index) {
            if (line_[index] == '*') {
                star = index;
                break;
            }
        }
        if (star == 0U || star + 3U != length_)
            return false;
        const int high = Hex(line_[star + 1U]);
        const int low = Hex(line_[star + 2U]);
        if (high < 0 || low < 0)
            return false;
        std::uint8_t checksum = 0U;
        for (std::size_t index = 1U; index < star; ++index) {
            checksum ^= static_cast<std::uint8_t>(line_[index]);
        }
        return checksum == static_cast<std::uint8_t>((high << 4U) | low);
    }

    [[nodiscard]] static bool EndsWith(const char* value, const char* suffix) noexcept {
        std::size_t length = 0U;
        while (value[length] != '\0') ++length;
        return length >= 3U && value[length - 3U] == suffix[0U] &&
               value[length - 2U] == suffix[1U] && value[length - 1U] == suffix[2U] &&
               suffix[3U] == '\0';
    }

    [[nodiscard]] static bool ParseUnsigned(const char* text, std::uint32_t& output) noexcept {
        if (text == nullptr || *text < '0' || *text > '9')
            return false;
        std::uint32_t value = 0U;
        while (*text >= '0' && *text <= '9') {
            const std::uint32_t digit = static_cast<std::uint32_t>(*text - '0');
            if (value > (UINT32_MAX - digit) / 10U)
                return false;
            value = value * 10U + digit;
            ++text;
        }
        if (*text != '\0')
            return false;
        output = value;
        return true;
    }

    [[nodiscard]] static bool ParseFixedMilli(const char* text, std::uint32_t& output) noexcept {
        if (text == nullptr || *text < '0' || *text > '9')
            return false;
        std::uint32_t whole = 0U;
        while (*text >= '0' && *text <= '9') {
            const std::uint32_t digit = static_cast<std::uint32_t>(*text - '0');
            if (whole > (UINT32_MAX - digit) / 10U)
                return false;
            whole = whole * 10U + digit;
            ++text;
        }
        std::uint32_t fraction = 0U;
        std::uint32_t digits = 0U;
        if (*text == '.') {
            ++text;
            while (*text >= '0' && *text <= '9') {
                if (digits < 3U)
                    fraction = fraction * 10U + static_cast<std::uint32_t>(*text - '0');
                ++digits;
                ++text;
            }
            if (digits == 0U)
                return false;
        }
        if (*text != '\0')
            return false;
        while (digits < 3U) {
            fraction *= 10U;
            ++digits;
        }
        if (whole > (UINT32_MAX - fraction) / 1000U)
            return false;
        output = whole * 1000U + fraction;
        return true;
    }

    [[nodiscard]] static bool ParseSignedMilli(const char* text, std::int32_t& output) noexcept {
        if (text == nullptr)
            return false;
        bool negative = false;
        if (*text == '-') {
            negative = true;
            ++text;
        } else if (*text == '+') {
            ++text;
        }
        std::uint32_t magnitude = 0U;
        if (!ParseFixedMilli(text, magnitude) || magnitude > 2'147'483'648U)
            return false;
        if (negative) {
            output = magnitude == 2'147'483'648U ? std::numeric_limits<std::int32_t>::min()
                                                 : -static_cast<std::int32_t>(magnitude);
        } else {
            if (magnitude > static_cast<std::uint32_t>(INT32_MAX))
                return false;
            output = static_cast<std::int32_t>(magnitude);
        }
        return true;
    }

    [[nodiscard]] static bool ParseTime(const char* text, std::uint32_t& milliseconds) noexcept {
        if (text == nullptr)
            return false;
        for (std::size_t index = 0U; index < 6U; ++index) {
            if (text[index] < '0' || text[index] > '9')
                return false;
        }
        const std::uint32_t hour = static_cast<std::uint32_t>(text[0U] - '0') * 10U +
                                   static_cast<std::uint32_t>(text[1U] - '0');
        const std::uint32_t minute = static_cast<std::uint32_t>(text[2U] - '0') * 10U +
                                     static_cast<std::uint32_t>(text[3U] - '0');
        const std::uint32_t second = static_cast<std::uint32_t>(text[4U] - '0') * 10U +
                                     static_cast<std::uint32_t>(text[5U] - '0');
        if (hour >= 24U || minute >= 60U || second >= 60U)
            return false;
        text += 6U;
        std::uint32_t fraction_ms = 0U;
        std::uint32_t digits = 0U;
        if (*text == '.') {
            ++text;
            while (*text >= '0' && *text <= '9') {
                if (digits < 3U) {
                    fraction_ms = fraction_ms * 10U + static_cast<std::uint32_t>(*text - '0');
                }
                ++digits;
                ++text;
            }
            if (digits == 0U)
                return false;
        }
        if (*text != '\0')
            return false;
        while (digits < 3U) {
            fraction_ms *= 10U;
            ++digits;
        }
        milliseconds = ((hour * 60U + minute) * 60U + second) * 1000U + fraction_ms;
        return true;
    }

    [[nodiscard]] static bool ParseCoordinate(const char* text, char hemisphere, bool latitude,
                                              std::int32_t& output) noexcept {
        if (text == nullptr)
            return false;
        const char* cursor = text;
        std::uint32_t whole = 0U;
        std::size_t whole_digits = 0U;
        while (*cursor >= '0' && *cursor <= '9') {
            whole = whole * 10U + static_cast<std::uint32_t>(*cursor - '0');
            ++whole_digits;
            ++cursor;
        }
        if (*cursor != '.' || whole_digits != (latitude ? 4U : 5U))
            return false;
        ++cursor;
        std::uint32_t fraction = 0U;
        std::uint32_t denominator = 1U;
        std::size_t fraction_digits = 0U;
        while (*cursor >= '0' && *cursor <= '9') {
            if (fraction_digits >= 6U)
                return false;
            fraction = fraction * 10U + static_cast<std::uint32_t>(*cursor - '0');
            denominator *= 10U;
            ++fraction_digits;
            ++cursor;
        }
        if (*cursor != '\0' || fraction_digits == 0U)
            return false;
        const std::uint32_t degrees = whole / 100U;
        const std::uint32_t minutes_whole = whole % 100U;
        const std::uint32_t maximum_degrees = latitude ? 90U : 180U;
        if (degrees > maximum_degrees || minutes_whole >= 60U ||
            (degrees == maximum_degrees && (minutes_whole != 0U || fraction != 0U))) {
            return false;
        }
        const std::uint64_t minutes_numerator =
            static_cast<std::uint64_t>(minutes_whole) * denominator + fraction;
        const std::uint64_t fractional_degrees =
            (minutes_numerator * 10'000'000U + 30U * denominator) / (60U * denominator);
        const std::uint64_t magnitude =
            static_cast<std::uint64_t>(degrees) * 10'000'000U + fractional_degrees;
        const bool negative = hemisphere == (latitude ? 'S' : 'W');
        if (hemisphere != (latitude ? 'N' : 'E') && !negative)
            return false;
        output =
            negative ? -static_cast<std::int32_t>(magnitude) : static_cast<std::int32_t>(magnitude);
        return true;
    }

    [[nodiscard]] static std::size_t SplitFields(
        char* sentence, std::array<char*, kMaximumFields>& fields) noexcept {
        std::size_t count = 0U;
        fields[count++] = sentence;
        for (char* cursor = sentence; *cursor != '\0'; ++cursor) {
            if (*cursor == ',') {
                *cursor = '\0';
                if (count == fields.size())
                    return 0U;
                fields[count++] = cursor + 1U;
            }
        }
        return count;
    }

    [[nodiscard]] ParseResult ParseRmc(const std::array<char*, kMaximumFields>& fields,
                                       std::size_t count, Fix& candidate) noexcept {
        if (count < 10U || fields[2U][0U] == '\0' || fields[2U][1U] != '\0') {
            return ParseResult::Malformed;
        }
        if (fields[2U][0U] == 'V')
            return ParseResult::NoFix;
        if (fields[2U][0U] != 'A' || fields[4U][0U] == '\0' || fields[4U][1U] != '\0' ||
            fields[6U][0U] == '\0' || fields[6U][1U] != '\0' ||
            !ParseTime(fields[1U], candidate.utc_time_ms) ||
            !ParseCoordinate(fields[3U], fields[4U][0U], true, candidate.latitude_deg_e7) ||
            !ParseCoordinate(fields[5U], fields[6U][0U], false, candidate.longitude_deg_e7)) {
            return ParseResult::Malformed;
        }
        std::uint32_t speed_milli_knots = 0U;
        if (fields[7U][0U] != '\0' && !ParseFixedMilli(fields[7U], speed_milli_knots)) {
            return ParseResult::Malformed;
        }
        candidate.ground_speed_mm_s = static_cast<std::uint32_t>(
            (static_cast<std::uint64_t>(speed_milli_knots) * 514'444U + 500'000U) / 1'000'000U);
        candidate.course_mdeg = 0U;
        if (fields[8U][0U] != '\0' && (!ParseFixedMilli(fields[8U], candidate.course_mdeg) ||
                                       candidate.course_mdeg >= 360'000U)) {
            return ParseResult::Malformed;
        }
        candidate.has_rmc = true;
        return ParseResult::Fix;
    }

    [[nodiscard]] ParseResult ParseGga(const std::array<char*, kMaximumFields>& fields,
                                       std::size_t count, Fix& candidate) noexcept {
        if (count < 12U)
            return ParseResult::Malformed;
        std::uint32_t quality = 0U;
        if (!ParseUnsigned(fields[6U], quality) || quality > UINT8_MAX) {
            return ParseResult::Malformed;
        }
        candidate.fix_quality = static_cast<std::uint8_t>(quality);
        if (quality == 0U)
            return ParseResult::NoFix;
        std::uint32_t satellites = 0U;
        if (fields[3U][0U] == '\0' || fields[3U][1U] != '\0' || fields[5U][0U] == '\0' ||
            fields[5U][1U] != '\0' || !ParseTime(fields[1U], candidate.utc_time_ms) ||
            !ParseCoordinate(fields[2U], fields[3U][0U], true, candidate.latitude_deg_e7) ||
            !ParseCoordinate(fields[4U], fields[5U][0U], false, candidate.longitude_deg_e7) ||
            !ParseUnsigned(fields[7U], satellites) || satellites > UINT8_MAX ||
            !ParseFixedMilli(fields[8U], candidate.hdop_milli) ||
            !ParseSignedMilli(fields[9U], candidate.altitude_mm)) {
            return ParseResult::Malformed;
        }
        candidate.satellites = static_cast<std::uint8_t>(satellites);
        candidate.has_gga = true;
        return ParseResult::Fix;
    }

    void PublishFix(const Fix& candidate, std::uint64_t now_us) noexcept {
        fix_.value = candidate;
        fix_.timestamp_us = now_us;
        Increment(fix_.sequence);
        fix_.validity = Validity::Valid;
        current_fix_ = candidate;
        status_.fix_active = true;
    }

    void ProcessLine(std::uint64_t now_us) noexcept {
        std::size_t star = 0U;
        if (!VerifyChecksum(star)) {
            Increment(counters_.checksum_errors);
            return;
        }
        Increment(counters_.sentences_ok);
        status_.last_sentence_us = now_us;
        line_[star] = '\0';
        std::array<char*, kMaximumFields> fields{};
        const std::size_t count = SplitFields(line_.data() + 1U, fields);
        if (count == 0U || fields[0U][0U] == '\0') {
            Increment(counters_.malformed);
            return;
        }

        SentenceType type = SentenceType::Other;
        ParseResult result = ParseResult::NoFix;
        Fix candidate = current_fix_;
        if (EndsWith(fields[0U], "RMC")) {
            type = SentenceType::Rmc;
            Increment(counters_.rmc);
            result = ParseRmc(fields, count, candidate);
        } else if (EndsWith(fields[0U], "GGA")) {
            type = SentenceType::Gga;
            Increment(counters_.gga);
            result = ParseGga(fields, count, candidate);
        } else {
            Increment(counters_.skipped);
        }
        status_.last_sentence = type;
        if (type == SentenceType::Other)
            return;
        if (result == ParseResult::Malformed) {
            Increment(counters_.malformed);
        } else if (result == ParseResult::NoFix) {
            status_.fix_active = false;
        } else {
            PublishFix(candidate, now_us);
        }
    }

    std::array<char, kLineCapacity> line_{};
    std::size_t length_{0U};
    Snapshot<Fix> fix_{};
    Fix current_fix_{};
    Counters counters_{};
    Status status_{};
    bool collecting_{false};
};

[[nodiscard]] constexpr bool FixStale(const Snapshot<Fix>& fix, const Status& status,
                                      std::uint64_t now_us, std::uint32_t stale_ms) noexcept {
    if (!status.fix_active || fix.validity != Validity::Valid || now_us < fix.timestamp_us) {
        return true;
    }
    return now_us - fix.timestamp_us > static_cast<std::uint64_t>(stale_ms) * 1000U;
}

}  // namespace gasb::gps

#endif
