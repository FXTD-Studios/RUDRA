#include "rudra/core/decimal.hpp"

#include <cfloat>
#include <cmath>
#include <limits>
#include <locale>
#include <sstream>
#include <string>

#if RUDRA_HAVE_FROM_CHARS_DOUBLE
#include <charconv>
#endif

namespace rudra {

namespace {
bool is_digit(char c) { return c >= '0' && c <= '9'; }
char lower(char c) { return (c >= 'A' && c <= 'Z') ? char(c - 'A' + 'a') : c; }
bool equals_nocase(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i)
        if (lower(a[i]) != b[i]) return false;
    return true;
}
// nan(n-char-sequence): letters, digits and '_' between the parentheses.
bool is_nan_text(std::string_view s) {
    if (s.size() < 3 || !equals_nocase(s.substr(0, 3), "nan")) return false;
    if (s.size() == 3) return true;
    if (s[3] != '(' || s.back() != ')') return false;
    for (char c : s.substr(4, s.size() - 5)) {
        const char l = lower(c);
        if (!(is_digit(c) || (l >= 'a' && l <= 'z') || c == '_')) return false;
    }
    return true;
}
}  // namespace

bool have_from_chars_double() noexcept {
#if RUDRA_HAVE_FROM_CHARS_DOUBLE
    return true;
#else
    return false;
#endif
}

std::errc parse_double_classic(std::string_view s, double& out) {
    std::string_view body = s;
    const bool negative = !body.empty() && body.front() == '-';
    if (negative) body.remove_prefix(1);
    if (body.empty()) return std::errc::invalid_argument;

    if (!is_digit(body.front()) && body.front() != '.') {
        if (equals_nocase(body, "inf") || equals_nocase(body, "infinity")) {
            out = negative ? -std::numeric_limits<double>::infinity() : std::numeric_limits<double>::infinity();
            return std::errc{};
        }
        if (is_nan_text(body)) {
            out = negative ? -std::numeric_limits<double>::quiet_NaN() : std::numeric_limits<double>::quiet_NaN();
            return std::errc{};
        }
        return std::errc::invalid_argument;
    }

    // digits [. digits] | . digits, then an optional exponent: the whole of body, or it is not from_chars' number.
    std::size_t i = 0, mantissa_digits = 0;
    bool nonzero = false;
    while (i < body.size() && is_digit(body[i])) { nonzero |= body[i] != '0'; ++i; ++mantissa_digits; }
    if (i < body.size() && body[i] == '.') {
        ++i;
        while (i < body.size() && is_digit(body[i])) { nonzero |= body[i] != '0'; ++i; ++mantissa_digits; }
    }
    if (mantissa_digits == 0) return std::errc::invalid_argument;
    if (i < body.size() && (body[i] == 'e' || body[i] == 'E')) {
        std::size_t j = i + 1;
        if (j < body.size() && (body[j] == '+' || body[j] == '-')) ++j;
        const std::size_t first_exponent_digit = j;
        while (j < body.size() && is_digit(body[j])) ++j;
        if (j == first_exponent_digit) return std::errc::invalid_argument;   // "1e": from_chars stops at 'e'
        i = j;
    }
    if (i != body.size()) return std::errc::invalid_argument;

    std::istringstream in{std::string(s)};
    in.imbue(std::locale::classic());
    in.unsetf(std::ios_base::skipws);
    double v = 0.0;
    in >> v;
    // The grammar above is checked, so the stream either read all of it or met a range error: libc++ flags a
    // subnormal result (ERANGE) although its value is correct, libstdc++ flags overflow with DBL_MAX, libc++ with inf.
    const bool consumed = in.eof() || in.peek() == std::char_traits<char>::eof();
    if (!consumed) return std::errc::invalid_argument;
    if (std::isinf(v)) return std::errc::result_out_of_range;
    if (in.fail()) {
        if (std::fabs(v) == DBL_MAX) return std::errc::result_out_of_range;
        if (v == 0.0 && nonzero) return std::errc::result_out_of_range;
        if (!(v != 0.0 && std::fabs(v) < DBL_MIN)) return std::errc::invalid_argument;   // only a subnormal passes
    }
    if (v == 0.0 && nonzero) return std::errc::result_out_of_range;                      // underflow to zero
    out = (negative && v == 0.0) ? -0.0 : v;
    return std::errc{};
}

std::errc parse_double(std::string_view s, double& out) {
#if RUDRA_HAVE_FROM_CHARS_DOUBLE
    double v = 0.0;
    const char* const end = s.data() + s.size();
    const auto r = std::from_chars(s.data(), end, v);
    if (r.ec != std::errc{}) return r.ec;
    if (r.ptr != end) return std::errc::invalid_argument;
    out = v;
    return std::errc{};
#else
    return parse_double_classic(s, out);
#endif
}

}  // namespace rudra
