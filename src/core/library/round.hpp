// Rounding of the script maths library (spec 8.1 of the library-and-packs design): half away from zero, as BGT rounds.
// Contract:
// - round_half_away(x): the integer nearest x, halves away from zero; the sign of a zero result is x's. NaN and the
//   infinities come back unchanged.
// - round_digits(x, digits): x rounded half away from zero at digits decimal places (digits < 0 rounds to tens, hundreds
//   and so on), applied to the shortest decimal form that reads back as x, so binary representation error never shows:
//   round_digits(2.675, 2) is 2.68. The result is the double nearest that decimal (infinity when it rounds past the largest
//   double), with x's sign. NaN and the infinities come back unchanged, and so does x for digits >= 17.
// - round_digits_exact(x, digits): the same result, always through the decimal digits. round_digits takes a multiply-round
//   fast path where it provably agrees and calls this otherwise; it is exported for the property test.
// - RoundingFunctions: what scripts call as floor, ceil, trunc and round with one argument. floor, ceil and trunc give x's sign
//   to a zero, as the C library's do, and round is round_half_away. All four give back a NaN with every bit it had.
// - portable_rounding(): the functions without an instruction for it, for a processor that has none.
// - fastest_rounding(): the functions with the processor's own instruction where this one has it (SSE4.1, or arm64), the
//   portable ones otherwise. The results are the same bit for bit.
#pragma once

namespace zodiac {
struct RoundingFunctions{
double (*floor)(double);
double (*ceil)(double);
double (*trunc)(double);
double (*round)(double);
};
RoundingFunctions portable_rounding() noexcept;
RoundingFunctions fastest_rounding() noexcept;
double round_half_away(double x) noexcept;
double round_digits(double x,int digits) noexcept;
double round_digits_exact(double x,int digits) noexcept;
}
