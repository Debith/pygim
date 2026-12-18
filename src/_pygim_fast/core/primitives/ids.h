#pragma once
// core/primitives/ids.h — random ids: `uuid`, the standard 128-bit form databases store, and `id`,
// every bit random, 128 to 1024 bits wide. Their Python faces are pygim.Uuid and pygim.Id.
//
//     uuid::make()                       a new version 4 id: 122 random bits, version and variant fixed
//     uuid::parse("6ba7b810-9dad-…")     any standard UUID, whatever its version, or nothing
//     id::make(256)                      a new 256-bit id, every bit random
//     id::parse_hex("0011…eeff")         the width is the text's: 32 hex digits are 128 bits
//
// A uuid makes only version 4 and reads any version (Debith, 2026-12-13, on reading non-v4
// UUIDs: "Read any, make v4"); an id's width is a number, not a class per width (Debith,
// 2026-12-13: "Id(bits=…)"). Both are values: equal, ordered and hashed by their bits, an id by
// its width first. Their randomness is the kernel's (kernel/rng/sources.h): each thread its own
// table, seeded from the system, with no lock between threads, and a forked child seeds again.
//
// CORE layer: pybind-free and constexpr; a new id is constexpr when its source of numbers is.

#include <algorithm>
#include <array>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "../../errors/core.h"
#include "../../kernel/rng/sources.h"

namespace pygim::primitives {

namespace ids_detail {
inline constexpr char hex_digits[] = "0123456789abcdef";
[[nodiscard]] constexpr int hex_value(char c) noexcept {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}
/// Words from big-endian hex digits, 16 a word; nothing if any is not a hex digit.
template <std::size_t N>
[[nodiscard]] constexpr bool words_from_hex(std::string_view hex, std::array<std::uint64_t, N>& out, std::size_t words) noexcept {
    for (std::size_t w = 0; w < words; ++w) {
        std::uint64_t v = 0;
        for (std::size_t k = 0; k < 16; ++k) {
            const int d = hex_value(hex[w * 16 + k]);
            if (d < 0) return false;
            v = (v << 4) | static_cast<std::uint64_t>(d);
        }
        out[w] = v;
    }
    return true;
}
[[nodiscard]] constexpr std::uint64_t word_from_bytes(const std::uint8_t* b) noexcept {
    std::uint64_t v = 0;
    for (int k = 0; k < 8; ++k) v = (v << 8) | b[k];
    return v;
}
constexpr void bytes_from_word(std::uint64_t v, std::uint8_t* b) noexcept {
    for (int k = 7; k >= 0; --k, v >>= 8) b[k] = static_cast<std::uint8_t>(v & 0xff);
}
[[nodiscard]] constexpr std::uint64_t mix_words(std::span<const std::uint64_t> words) noexcept {
    std::uint64_t h = words.size();
    for (std::uint64_t w : words) h = rng::splitmix64_mix(h ^ w);
    return h;
}
}  // namespace ids_detail

class uuid {
public:
    /// The nil UUID, all zero bits; uuid::make() is a new one.
    constexpr uuid() noexcept = default;

    /// A new version 4 id from the calling thread's fresh numbers.
    template <rng::fresh_numbers Source = rng::fresh>
    [[nodiscard]] static constexpr uuid make() {
        std::uint64_t w[2]{};
        Source::take(w);
        return as_v4(w[0], w[1]);
    }
    /// `out.size() / 2` new version 4 ids as words, two an id, most significant first.
    template <rng::fresh_numbers Source = rng::fresh>
    static void make_words(std::span<std::uint64_t> out) {
        Source::take(out);
        for (std::size_t i = 0; i + 1 < out.size(); i += 2) {
            const uuid u = as_v4(out[i], out[i + 1]);
            out[i] = u.m_hi;
            out[i + 1] = u.m_lo;
        }
    }

    [[nodiscard]] static constexpr uuid from_words(std::uint64_t hi, std::uint64_t lo) noexcept { return uuid(hi, lo); }
    /// The same bits with version 4's version and variant set: random words made a version 4 id.
    [[nodiscard]] constexpr uuid as_version_4() const noexcept { return as_v4(m_hi, m_lo); }
    /// 16 bytes, most significant first, as uuid.UUID.bytes.
    [[nodiscard]] static constexpr uuid from_bytes(std::span<const std::uint8_t, 16> b) noexcept {
        return uuid(ids_detail::word_from_bytes(b.data()), ids_detail::word_from_bytes(b.data() + 8));
    }
    /// The spellings uuid.UUID reads: "urn:" and "uuid:" dropped, braces stripped from the ends,
    /// dashes dropped, then 32 hex digits of either case. Nothing for anything else.
    [[nodiscard]] static constexpr std::optional<uuid> parse(std::string_view text) noexcept {
        std::array<char, 64> buf{};
        std::size_t n = 0;
        // as uuid.UUID: replace('urn:', '').replace('uuid:', ''), then strip('{}'), then replace('-', '')
        std::array<char, 256> first{};
        std::size_t m = 0;
        if (text.size() > first.size()) return std::nullopt;
        for (std::size_t i = 0; i < text.size();) {
            if (text.substr(i, 4) == "urn:") { i += 4; continue; }
            first[m++] = text[i++];
        }
        std::array<char, 256> second{};
        std::size_t k = 0;
        const std::string_view after_urn(first.data(), m);
        for (std::size_t i = 0; i < after_urn.size();) {
            if (after_urn.substr(i, 5) == "uuid:") { i += 5; continue; }
            second[k++] = after_urn[i++];
        }
        std::string_view rest(second.data(), k);
        while (!rest.empty() && (rest.front() == '{' || rest.front() == '}')) rest.remove_prefix(1);
        while (!rest.empty() && (rest.back() == '{' || rest.back() == '}')) rest.remove_suffix(1);
        for (char c : rest) {
            if (c == '-') continue;
            if (n == buf.size()) return std::nullopt;
            buf[n++] = c;
        }
        if (n != 32) return std::nullopt;
        std::array<std::uint64_t, 2> w{};
        if (!ids_detail::words_from_hex(std::string_view(buf.data(), 32), w, 2)) return std::nullopt;
        return uuid(w[0], w[1]);
    }

    [[nodiscard]] constexpr std::uint64_t hi() const noexcept { return m_hi; }
    [[nodiscard]] constexpr std::uint64_t lo() const noexcept { return m_lo; }
    [[nodiscard]] constexpr std::array<std::uint8_t, 16> bytes() const noexcept {
        std::array<std::uint8_t, 16> b{};
        ids_detail::bytes_from_word(m_hi, b.data());
        ids_detail::bytes_from_word(m_lo, b.data() + 8);
        return b;
    }
    /// 32 lowercase hex digits.
    [[nodiscard]] constexpr std::array<char, 32> hex() const noexcept {
        std::array<char, 32> out{};
        for (int k = 0; k < 16; ++k) {
            out[k] = ids_detail::hex_digits[(m_hi >> (60 - 4 * k)) & 0xf];
            out[16 + k] = ids_detail::hex_digits[(m_lo >> (60 - 4 * k)) & 0xf];
        }
        return out;
    }
    /// The 8-4-4-4-12 form, lowercase, as str(uuid.UUID).
    [[nodiscard]] constexpr std::array<char, 36> text() const noexcept {
        const auto h = hex();
        std::array<char, 36> out{};
        std::size_t o = 0;
        for (std::size_t i = 0; i < 32; ++i) {
            if (i == 8 || i == 12 || i == 16 || i == 20) out[o++] = '-';
            out[o++] = h[i];
        }
        return out;
    }
    /// The version, where the variant is the standard one (RFC 9562's 10x); nothing otherwise,
    /// as uuid.UUID.version.
    [[nodiscard]] constexpr std::optional<int> version() const noexcept {
        if ((m_lo >> 62) != 0b10) return std::nullopt;
        return static_cast<int>((m_hi >> 12) & 0xf);
    }
    [[nodiscard]] constexpr std::uint64_t hash() const noexcept {
        const std::uint64_t w[2] = {m_hi, m_lo};
        return ids_detail::mix_words(w);
    }

    friend constexpr bool operator==(const uuid&, const uuid&) = default;
    friend constexpr std::strong_ordering operator<=>(const uuid&, const uuid&) = default;   // by value, as int(u)

private:
    constexpr uuid(std::uint64_t hi, std::uint64_t lo) noexcept : m_hi(hi), m_lo(lo) {}
    [[nodiscard]] static constexpr uuid as_v4(std::uint64_t hi, std::uint64_t lo) noexcept {
        return uuid((hi & 0xffff'ffff'ffff'0fffULL) | 0x0000'0000'0000'4000ULL,
                    (lo & 0x3fff'ffff'ffff'ffffULL) | 0x8000'0000'0000'0000ULL);
    }

    std::uint64_t m_hi = 0;   // bytes 0-7
    std::uint64_t m_lo = 0;   // bytes 8-15
};

class id {
public:
    static constexpr std::size_t min_bits = 128;
    static constexpr std::size_t max_bits = 1024;
    static constexpr std::size_t max_words = max_bits / 64;

    [[nodiscard]] static constexpr bool takes_bits(std::size_t bits) noexcept {
        return bits % 64 == 0 && bits >= min_bits && bits <= max_bits;
    }

    /// A new id of `bits` random bits from the calling thread's fresh numbers.
    template <rng::fresh_numbers Source = rng::fresh>
    [[nodiscard]] static constexpr id make(std::size_t bits = min_bits) {
        require_bits(bits);
        id out;
        out.m_words = static_cast<std::uint8_t>(bits / 64);
        Source::take(std::span(out.m_w.data(), out.m_words));
        return out;
    }

    /// An id of the given words, most significant first; 2 to 16 of them.
    [[nodiscard]] static constexpr id from_words(std::span<const std::uint64_t> words) {
        require_bits(words.size() * 64);
        id out;
        out.m_words = static_cast<std::uint8_t>(words.size());
        std::copy(words.begin(), words.end(), out.m_w.begin());
        return out;
    }
    /// Bytes, most significant first; their count is the width, a multiple of 8 from 16 to 128.
    [[nodiscard]] static constexpr std::optional<id> from_bytes(std::span<const std::uint8_t> b) noexcept {
        if (!takes_bits(b.size() * 8)) return std::nullopt;
        id out;
        out.m_words = static_cast<std::uint8_t>(b.size() / 8);
        for (std::size_t w = 0; w < out.m_words; ++w) out.m_w[w] = ids_detail::word_from_bytes(b.data() + 8 * w);
        return out;
    }
    /// Hex digits of either case, 16 a word; their count is the width. Nothing for anything else.
    [[nodiscard]] static constexpr std::optional<id> parse_hex(std::string_view hex) noexcept {
        if (!takes_bits(hex.size() * 4)) return std::nullopt;
        id out;
        out.m_words = static_cast<std::uint8_t>(hex.size() / 16);
        if (!ids_detail::words_from_hex(hex, out.m_w, out.m_words)) return std::nullopt;
        return out;
    }

    [[nodiscard]] constexpr std::size_t bits() const noexcept { return std::size_t{m_words} * 64; }
    [[nodiscard]] constexpr std::span<const std::uint64_t> words() const noexcept { return {m_w.data(), m_words}; }
    /// The bytes, most significant first, into `out`, which holds bits() / 8.
    constexpr void bytes(std::span<std::uint8_t> out) const noexcept {
        for (std::size_t w = 0; w < m_words; ++w) ids_detail::bytes_from_word(m_w[w], out.data() + 8 * w);
    }
    /// Lowercase hex, two digits a byte.
    [[nodiscard]] std::string hex() const {
        std::string out(std::size_t{m_words} * 16, '0');
        for (std::size_t w = 0; w < m_words; ++w)
            for (int k = 0; k < 16; ++k) out[w * 16 + k] = ids_detail::hex_digits[(m_w[w] >> (60 - 4 * k)) & 0xf];
        return out;
    }
    [[nodiscard]] constexpr std::uint64_t hash() const noexcept { return ids_detail::mix_words(words()); }

    friend constexpr bool operator==(const id& a, const id& b) noexcept {
        return a.m_words == b.m_words && std::equal(a.m_w.begin(), a.m_w.begin() + a.m_words, b.m_w.begin());
    }
    /// Narrower first; within a width, by value.
    friend constexpr std::strong_ordering operator<=>(const id& a, const id& b) noexcept {
        if (const auto c = a.m_words <=> b.m_words; c != 0) return c;
        return std::lexicographical_compare_three_way(a.m_w.begin(), a.m_w.begin() + a.m_words, b.m_w.begin(), b.m_w.begin() + b.m_words);
    }

private:
    constexpr id() noexcept = default;
    static constexpr void require_bits(std::size_t bits) {
        if (!takes_bits(bits))
            throw errors::invalid_value("an Id is a multiple of 64 bits from 128 to 1024, not " + std::to_string(bits));
    }

    std::array<std::uint64_t, max_words> m_w{};
    std::uint8_t m_words = 2;
};

// Caller-shaped: pygim.Uuid reads a database's id and writes it back the same; pygim.Id reads its hex.
static_assert([] {
    const auto u = uuid::parse("{6BA7B810-9DAD-11D1-80B4-00C04FD430C8}");
    const auto t = u->text();
    return u && std::string_view(t.data(), 36) == "6ba7b810-9dad-11d1-80b4-00c04fd430c8" && u->version() == 1 &&
           uuid::parse("urn:uuid:6ba7b8109dad11d180b400c04fd430c8") == u && !uuid::parse("6ba7b810") &&
           uuid::from_bytes(u->bytes()) == *u;
}());
static_assert([] {
    const auto a = id::parse_hex("00112233445566778899AABBCCDDEEFF");
    return a && a->bits() == 128 && a->words()[1] == 0x8899aabbccddeeffULL && !id::parse_hex("0011") &&
           *a < *id::parse_hex(std::string_view("0000000000000000000000000000000000000000000000000000000000000000"));
}());

}  // namespace pygim::primitives
