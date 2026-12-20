#pragma once
// Decimal text to double without the process locale.
//
// std::from_chars for double is the reference: locale-independent and correctly rounded. Apple's libc++ (Xcode 16,
// the macos-15 runner) declares it deleted, so the macOS core and HDR probe did not build (RC1 audit, native run
// #652, qa_metrics.cpp:23). CMake probes the overload by compiling and linking it with this toolchain and deployment
// target (RUDRA_HAVE_FROM_CHARS_DOUBLE); where it is missing, parse_double uses parse_double_classic, which reads the
// same grammar through a stream imbued with the classic locale. The process locale is never read or changed.

#include <string_view>
#include <system_error>

namespace rudra {

// True when parse_double is std::from_chars; false when it is parse_double_classic.
bool have_from_chars_double() noexcept;

// std::from_chars(s.begin(), s.end(), out) for double (chars_format::general), but the whole of s must be read.
// Returns std::errc{} and sets out; or invalid_argument (not a number, or text left over) or result_out_of_range
// (overflow, or a non-zero value that underflows to zero), leaving out unchanged. Accepts what from_chars accepts:
// an optional '-', decimal digits with an optional point and exponent, inf, infinity, nan and nan(chars), any case.
// No leading '+', no white space, no hexadecimal.
std::errc parse_double(std::string_view s, double& out);

// The fallback, compiled on every platform so it is tested against from_chars wherever both exist.
std::errc parse_double_classic(std::string_view s, double& out);

}  // namespace rudra
