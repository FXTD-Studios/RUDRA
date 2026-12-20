#include <gtest/gtest.h>

#include <charconv>
#include <clocale>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <locale>
#include <optional>
#include <random>
#include <string>
#include <utility>
#include <vector>

#include "rudra/core/decimal.hpp"
#include "rudra/core/qa_metrics.hpp"

// RC1 audit, native run #652: Apple libc++ has no std::from_chars for double, so qa_metrics.cpp:23 did not build on
// macOS 15. rudra::parse_double is from_chars where the toolchain has it and a classic-locale stream where not; both
// are tested here on every platform, against each other, against values Python computed, and under a comma locale.

namespace {

std::uint64_t bits(double v) { std::uint64_t b; std::memcpy(&b, &v, sizeof b); return b; }

using Parser = std::errc (*)(std::string_view, double&);
const std::pair<const char*, Parser> kParsers[] = {{"parse_double", &rudra::parse_double},
                                                   {"parse_double_classic", &rudra::parse_double_classic}};

std::string shortest(double v) {
    char buf[64];
    auto r = std::to_chars(buf, buf + sizeof buf, v);
    return {buf, r.ptr};
}
std::string general6(double v) {
    char buf[64];
    auto r = std::to_chars(buf, buf + sizeof buf, v, std::chars_format::general, 6);
    return {buf, r.ptr};
}

// float(f"{v:.6g}") from CPython 3.12, as hex: rounding ties, the doubles each side of them, negative zero, the
// subnormal boundary (2.2250738585072014e-308 rounds to a subnormal) and the largest doubles.
const std::vector<std::pair<double, double>> kPythonRound6 = {
#include "decimal_round6_cases.inc"
};

// Restores the C and C++ global locales however the test ends.
struct LocaleGuard {
    std::string c = std::setlocale(LC_ALL, nullptr);
    std::locale cpp = std::locale();
    ~LocaleGuard() { std::setlocale(LC_ALL, c.c_str()); std::locale::global(cpp); }
};

// A locale whose decimal separator is a comma, if this system has one.
std::optional<std::string> comma_locale() {
    for (const char* name : {"de_DE.UTF-8", "de_DE.utf8", "de_DE", "fr_FR.UTF-8", "fr_FR.utf8", "German_Germany.1252",
                             "de-DE"}) {
        if (std::setlocale(LC_ALL, name) && std::localeconv()->decimal_point[0] == ',') return std::string(name);
    }
    return std::nullopt;
}

}  // namespace

TEST(Decimal, BothParsersReadWhatToCharsWritesExactly) {
    std::mt19937_64 rng(20261219);
    std::vector<double> values = {0.0, -0.0, 1.0, -1.0, 0.1, 1e-7, 123456.0, 5e-324, 2.2250738585072014e-308,
                                  std::numeric_limits<double>::max(), std::numeric_limits<double>::lowest(),
                                  std::numeric_limits<double>::min()};
    for (int i = 0; i < 20000; ++i) {
        std::uint64_t b = rng();
        double v; std::memcpy(&v, &b, sizeof v);
        if (std::isfinite(v)) values.push_back(v);
        values.push_back(std::ldexp(std::uniform_real_distribution<double>(0.5, 1.0)(rng), int(rng() % 80) - 40));
    }
    for (double v : values) {
        for (const auto& text : {shortest(v), general6(v)}) {
            double a = 0.0, c = 0.0;
            ASSERT_EQ(rudra::parse_double(text, a), std::errc{}) << text;
            ASSERT_EQ(rudra::parse_double_classic(text, c), std::errc{}) << text;
            ASSERT_EQ(bits(a), bits(c)) << text;
            if (text == shortest(v)) ASSERT_EQ(bits(a), bits(v)) << text;   // shortest round trip is exact
        }
    }
}

TEST(Decimal, AdjacentDoublesStayDistinct) {
    for (double t : {0.1234565, 1.0000005, 123456.5, 1e-300, 1e300, 2.2250738585072014e-308}) {
        for (double v : {std::nextafter(t, 0.0), t, std::nextafter(t, 1e308)}) {
            for (const auto& [name, parse] : kParsers) {
                double got = 0.0;
                ASSERT_EQ(parse(shortest(v), got), std::errc{}) << name << ' ' << shortest(v);
                EXPECT_EQ(bits(got), bits(v)) << name << ' ' << shortest(v);
            }
        }
    }
}

TEST(Decimal, Round6EqualsPythonAtRoundingBoundaries) {
    for (auto [in, want] : kPythonRound6) {
        const auto got = rudra::qa::round6(in);
        ASSERT_TRUE(got.has_value()) << shortest(in);
        EXPECT_EQ(bits(*got), bits(want)) << shortest(in) << " -> " << shortest(*got) << ", Python " << shortest(want);
        double classic = 0.0;
        ASSERT_EQ(rudra::parse_double_classic(general6(in), classic), std::errc{}) << general6(in);
        EXPECT_EQ(bits(classic), bits(want)) << general6(in);
    }
}

TEST(Decimal, NegativeZeroKeepsItsSign) {
    for (const auto& [name, parse] : kParsers) {
        for (const char* s : {"-0", "-0.0", "-0e5", "-.0", "-0.000e-400"}) {
            double v = 1.0;
            ASSERT_EQ(parse(s, v), std::errc{}) << name << ' ' << s;
            EXPECT_EQ(v, 0.0) << name << ' ' << s;
            EXPECT_TRUE(std::signbit(v)) << name << ' ' << s;
        }
    }
    const auto r = rudra::qa::round6(-0.0);
    ASSERT_TRUE(r.has_value());
    EXPECT_TRUE(std::signbit(*r));
}

TEST(Decimal, MalformedTextIsRejectedAndLeavesTheOutputAlone) {
    for (const auto& [name, parse] : kParsers) {
        for (const char* s : {"", "-", "+1", " 1", "1 ", "1e", "1e+", "1e-", ".", "-.", "e5", "0x1p3", "1,5", "1..2",
                              "1.2.3", "inf ", "infinit", "nan(", "nan(a b)", "--1", "1e5.0", "١"}) {
            double v = 42.0;
            EXPECT_EQ(parse(s, v), std::errc::invalid_argument) << name << " '" << s << "'";
            EXPECT_EQ(v, 42.0) << name << " '" << s << "'";
        }
    }
}

TEST(Decimal, RangeErrorsMatchFromChars) {
    for (const auto& [name, parse] : kParsers) {
        for (const char* s : {"1e400", "-1e400", "1e-400", "-2e-400", "1.8e308"}) {
            double v = 42.0;
            EXPECT_EQ(parse(s, v), std::errc::result_out_of_range) << name << ' ' << s;
            EXPECT_EQ(v, 42.0) << name << ' ' << s;
        }
        double v = 1.0;
        EXPECT_EQ(parse("0e-400", v), std::errc{}) << name;
        EXPECT_EQ(v, 0.0);
        EXPECT_EQ(parse("4.94066e-324", v), std::errc{}) << name;   // subnormal: libc++'s stream flags it, value right
        EXPECT_EQ(v, 5e-324);
        EXPECT_EQ(parse("1.7976931348623157e308", v), std::errc{}) << name;
        EXPECT_EQ(v, std::numeric_limits<double>::max());
    }
}

TEST(Decimal, NonFiniteSpellingsAsFromChars) {
    for (const auto& [name, parse] : kParsers) {
        double v = 0.0;
        for (const char* s : {"inf", "INF", "Infinity", "-inf"}) {
            ASSERT_EQ(parse(s, v), std::errc{}) << name << ' ' << s;
            EXPECT_TRUE(std::isinf(v)) << name << ' ' << s;
            EXPECT_EQ(std::signbit(v), s[0] == '-') << name << ' ' << s;
        }
        for (const char* s : {"nan", "NaN", "-nan", "nan(123_abc)"}) {
            ASSERT_EQ(parse(s, v), std::errc{}) << name << ' ' << s;
            EXPECT_TRUE(std::isnan(v)) << name << ' ' << s;
        }
    }
}

TEST(Decimal, CommaDecimalLocaleChangesNothing) {
    LocaleGuard guard;
    const auto name = comma_locale();
    if (!name) GTEST_SKIP() << "no comma-decimal locale on this system";
    try { std::locale::global(std::locale(*name)); } catch (const std::runtime_error&) {}
    for (const auto& [pname, parse] : kParsers) {
        double v = 0.0;
        ASSERT_EQ(parse("0.5", v), std::errc{}) << pname << " under " << *name;
        EXPECT_EQ(v, 0.5);
        EXPECT_EQ(parse("0,5", v), std::errc::invalid_argument) << pname << " under " << *name;
    }
    for (auto [in, want] : kPythonRound6) {
        const auto got = rudra::qa::round6(in);
        ASSERT_TRUE(got.has_value());
        EXPECT_EQ(bits(*got), bits(want)) << shortest(in) << " under " << *name;
    }
    EXPECT_EQ(std::localeconv()->decimal_point[0], ',');   // the process locale was not changed under us
}

TEST(Decimal, ReportsWhichImplementationThisBuildUses) {
    RecordProperty("from_chars_double", rudra::have_from_chars_double() ? "yes" : "no (classic-locale fallback)");
    SUCCEED();
}
