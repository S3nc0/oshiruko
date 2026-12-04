// Copyright 2010-2021, Google Inc.
// All rights reserved.
//
// Redistribution and use in source and binary forms, with or without
// modification, are permitted provided that the following conditions are
// met:
//
//     * Redistributions of source code must retain the above copyright
// notice, this list of conditions and the following disclaimer.
//     * Redistributions in binary form must reproduce the above
// copyright notice, this list of conditions and the following disclaimer
// in the documentation and/or other materials provided with the
// distribution.
//     * Neither the name of Google Inc. nor the names of its
// contributors may be used to endorse or promote products derived from
// this software without specific prior written permission.
//
// THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
// "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
// LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
// A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
// OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
// SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
// LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
// DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
// THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
// (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
// OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

#include "rewriter/calculator/calculator.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <numbers>
#include <optional>
#include <string>
#include <vector>

#include "absl/log/check.h"
#include "absl/log/log.h"
#include "absl/strings/ascii.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_format.h"
#include "absl/strings/string_view.h"
#include "absl/strings/strip.h"
#include "base/japanese_util.h"
#include "base/number_util.h"

namespace mozc {
namespace {

using TokenType = Calculator::TokenType;
using Token = Calculator::Token;

// Security and performance limits for the calculator.
// Set to 2048 bytes and 256 operations to pass the existing stress test suite
// which contains extremely long and complex automatically generated
// expressions.
constexpr size_t kMaxInputLength = 2048;
constexpr int kMaxOperations = 256;

// Context holding the current state of parsing.
// It groups the tokens array and the processing index to simplify arguments.
struct ParserContext {
  const std::vector<Token>& tokens;
  size_t pos = 0;
  int operation_count = 0;
  // Oshiruko: true while every number and every step is an integer below 2^53
  // and no function other than abs was used (see FormatResult).
  bool exact_integer = true;
};

// Detailed Grammar & Association Rules:
//
// -----------------------------------------------------------------------------
// 1. Precedence (from lowest to highest):
//    Expression : '+' | '-'               (Left-associative)
//    Term       : '*' | '/' | '%'         (Left-associative)
//    Unary      : '+' | '-'               (Prefix, right-associative)
//    Factor     : '^'                     (Right-associative)
//    Primary    : Integer | Function | '(' Expression ')'
//
//    Note: Factor := Primary ('^' Unary)?. '^' binds tighter than a unary sign
//    on its left (e.g., -3^2 = -(3^2)), while its right operand accepts Unary
//    for signed exponents (e.g., 2^-3^2 = 2^(-(3^2))).
//
// -----------------------------------------------------------------------------
// 2. Behavior of right-associativity vs left-associativity:
//    - '+' and '-' (binary) are parsed using loop evaluation:
//        A + B + C is processed as (A + B) + C.
//    - '^' is right-associative:
//        A ^ B ^ C is processed as A ^ (B ^ C) via recursive calls
//        (ParseFactor -> ParseUnary -> ParseFactor).
//
// -----------------------------------------------------------------------------
// 3. Mutual Recursion:
//    - ParsePrimary <-> ParseExpression: handles parentheses '( Expression )'
//      and function arguments.
//    - ParseFactor <-> ParseUnary: allows signed exponents on the right of '^'
//      while keeping '^' higher precedence than a unary sign on its left.
//    - Forward declarations are used below only where required for these
//      cycles.
//    - Recursive calls are guarded by the operation count limit
//      (kMaxOperations) to prevent stack overflow.
// -----------------------------------------------------------------------------

// Oshiruko: every step carries an estimate of its absolute rounding error
// (Num::error), so the result is printed without the noise digits (at least 8
// significant digits, at most 15), and ParserContext::exact_integer tells when
// it is an exact integer, printed in full. Upstream
// printed every result with %.8g, which turned 123456789*10 into
// 1.2345679e+09. Which expressions are accepted did not change.
struct Num {
  double value = 0.0;
  double error = 0.0;
};

// 2^53. Below it a double holds every integer, and the sum, difference,
// product, quotient and remainder of two such integers is exact when it is an
// integer below it too.
constexpr double kExactIntegerLimit = 9007199254740992.0;
// Relative rounding error of one double operation (2^-53).
constexpr double kUnitRoundoff = 1.1102230246251565e-16;
// A double keeps 15 significant decimal digits of any input.
constexpr int kMaxSignificantDigits = 15;
// Upstream printed 8 (%.8g); a result never shows fewer.
constexpr int kMinSignificantDigits = 8;

void NoteValue(ParserContext& ctx, const double value) {
  if (!(std::fabs(value) < kExactIntegerLimit) ||
      value != std::trunc(value)) {
    ctx.exact_integer = false;
  }
}

// |spread| (the error carried in from the operands) plus the rounding of the
// operation that gave |value|.
Num Rounded(const double value, const double spread) {
  return Num{value, spread + std::fabs(value) * kUnitRoundoff};
}

std::string FormatResult(const Num& result, const bool exact_integer) {
  const double value = result.value;
  if (!std::isfinite(value)) {
    return absl::StrFormat("%.8g", value);  // As upstream, e.g. log(0).
  }
  if (value == 0.0) {
    return "0";  // Also for -0.
  }
  if (exact_integer) {
    return absl::StrFormat("%.0f", value);
  }
  const double magnitude = std::fabs(value);
  int digits = kMaxSignificantDigits;
  if (!std::isfinite(result.error)) {
    // The estimate overflowed (exp of an inexact huge argument, for example):
    // nothing is known about the digits, so print upstream's 8.
    digits = kMinSignificantDigits;
  } else if (result.error > 0.0) {
    // Only the digits above the rounding error, but never fewer than the 8
    // that upstream printed: 7472.4-7465.6 gives 6.8, not 6.79999999999927.
    // Clamped as a double, because log10 can give +-inf (a tiny error or a
    // tiny result) and casting that to int is undefined.
    const double above =
        std::floor(std::log10(magnitude / result.error));
    if (!(above > kMinSignificantDigits)) {  // Also NaN and -inf.
      digits = kMinSignificantDigits;
    } else if (above < kMaxSignificantDigits) {
      digits = static_cast<int>(above);
    }
  }
  if (magnitude < 1e-6 || magnitude >= 1e15) {
    return absl::StrFormat("%.*g", digits, value);
  }
  // Round to the digits first, then print in fixed notation without trailing
  // zeros.
  double rounded = value;
  if (!absl::SimpleAtod(absl::StrFormat("%.*e", digits - 1, value),
                        &rounded) ||
      rounded == 0.0) {
    return absl::StrFormat("%.*g", digits, value);
  }
  const int exponent =
      static_cast<int>(std::floor(std::log10(std::fabs(rounded))));
  std::string out =
      absl::StrFormat("%.*f", std::max(0, digits - 1 - exponent), rounded);
  if (out.find('.') != std::string::npos) {
    while (out.back() == '0') {
      out.pop_back();
    }
    if (out.back() == '.') {
      out.pop_back();
    }
  }
  return out;
}

std::optional<Num> ParseExpression(ParserContext& ctx);

std::optional<Num> ParsePrimary(ParserContext& ctx) {
  if (++ctx.operation_count > kMaxOperations) {
    return std::nullopt;
  }
  if (ctx.pos >= ctx.tokens.size()) {
    return std::nullopt;
  }
  if (ctx.tokens[ctx.pos].type == TokenType::INTEGER) {
    const Token& token = ctx.tokens[ctx.pos];
    ++ctx.pos;
    const bool was_exact = ctx.exact_integer;
    ctx.exact_integer = token.exact_integer;
    NoteValue(ctx, token.value);
    const bool exact = ctx.exact_integer;
    ctx.exact_integer = was_exact && exact;
    // A decimal such as 0.1 or a long integer has no exact double.
    return Num{token.value, exact ? 0.0 : std::fabs(token.value) * kUnitRoundoff};
  }
  if (ctx.tokens[ctx.pos].type == TokenType::LP) {
    ++ctx.pos;
    std::optional<Num> val = ParseExpression(ctx);
    if (!val.has_value()) {
      return std::nullopt;
    }
    if (ctx.pos >= ctx.tokens.size() ||
        ctx.tokens[ctx.pos].type != TokenType::RP) {
      return std::nullopt;
    }
    ++ctx.pos;
    return val;
  }

  if (ctx.tokens[ctx.pos].type == TokenType::FUNC_SQRT) {
    ++ctx.pos;
    std::optional<Num> arg = ParsePrimary(ctx);
    if (!arg.has_value() || arg->value < 0.0) {
      return std::nullopt;
    }
    ctx.exact_integer = false;
    const double result = std::sqrt(arg->value);
    // d sqrt(a) = da / (2 sqrt(a)).
    return Rounded(result, result > 0.0 ? arg->error / (2.0 * result)
                                        : std::sqrt(arg->error));
  }

  // Handle mathematical functions (e.g. log, sin, cos)
  TokenType type = ctx.tokens[ctx.pos].type;
  if (type == TokenType::FUNC_LOG || type == TokenType::FUNC_LN ||
      type == TokenType::FUNC_EXP || type == TokenType::FUNC_SIN ||
      type == TokenType::FUNC_COS || type == TokenType::FUNC_TAN ||
      type == TokenType::FUNC_ABS) {
    ++ctx.pos;
    // Require left parenthesis '('
    if (ctx.pos >= ctx.tokens.size() ||
        ctx.tokens[ctx.pos].type != TokenType::LP) {
      return std::nullopt;
    }
    ++ctx.pos;
    std::optional<Num> arg = ParseExpression(ctx);
    if (!arg.has_value()) {
      return std::nullopt;
    }
    // Require right parenthesis ')'
    if (ctx.pos >= ctx.tokens.size() ||
        ctx.tokens[ctx.pos].type != TokenType::RP) {
      return std::nullopt;
    }
    ++ctx.pos;

    const double a = arg->value;
    const double da = arg->error;
    if (type != TokenType::FUNC_ABS) {
      ctx.exact_integer = false;
    }
    if (type == TokenType::FUNC_LOG) {
      return Rounded(std::log10(a), da / (std::fabs(a) * std::numbers::ln10));
    } else if (type == TokenType::FUNC_LN) {
      return Rounded(std::log(a), da / std::fabs(a));
    } else if (type == TokenType::FUNC_EXP) {
      const double result = std::exp(a);
      return Rounded(result, result * da);
    } else if (type == TokenType::FUNC_SIN) {
      return Rounded(std::sin(a), da);
    } else if (type == TokenType::FUNC_COS) {
      return Rounded(std::cos(a), da);
    } else if (type == TokenType::FUNC_TAN) {
      const double result = std::tan(a);
      return Rounded(result, da * (1.0 + result * result));
    } else if (type == TokenType::FUNC_ABS) {
      return Num{std::abs(a), da};
    } else {
      DCHECK(false) << "Unreachable function type in ParsePrimary";
      return std::nullopt;
    }
  }

  return std::nullopt;
}

std::optional<Num> ParseUnary(ParserContext& ctx);

// factor := primary ('^' unary)?
// POW binds tighter than a unary sign on its left, e.g. -3^2 = -(3^2), but
// its right operand may carry a sign, e.g. 2^-2. POW is right-associative.
std::optional<Num> ParseFactor(ParserContext& ctx) {
  if (++ctx.operation_count > kMaxOperations) {
    return std::nullopt;
  }
  std::optional<Num> val = ParsePrimary(ctx);
  if (!val.has_value()) {
    return std::nullopt;
  }
  if (ctx.pos < ctx.tokens.size() &&
      ctx.tokens[ctx.pos].type == TokenType::POW) {
    ++ctx.pos;
    std::optional<Num> rhs = ParseUnary(ctx);
    if (!rhs.has_value()) {
      return std::nullopt;
    }
    const double a = val->value;
    const double b = rhs->value;
    const double result = std::pow(a, b);
    if (!std::isfinite(result)) {
      return std::nullopt;
    }
    NoteValue(ctx, result);
    // d(a^b) = a^b (b da / a + ln|a| db).
    double spread = 0.0;
    if (a != 0.0) {
      spread = std::fabs(result) * (std::fabs(b) * val->error / std::fabs(a) +
                                    std::fabs(std::log(std::fabs(a))) *
                                        rhs->error);
    } else if (b > 0.0) {
      spread = std::pow(val->error, b);
    }
    *val = Rounded(result, spread);
  }
  return val;
}

// unary := ('+' | '-') unary | factor
std::optional<Num> ParseUnary(ParserContext& ctx) {
  if (++ctx.operation_count > kMaxOperations) {
    return std::nullopt;
  }
  if (ctx.pos >= ctx.tokens.size()) {
    return std::nullopt;
  }
  TokenType op = ctx.tokens[ctx.pos].type;
  if (op == TokenType::PLUS) {
    ++ctx.pos;
    return ParseUnary(ctx);
  }
  if (op == TokenType::MINUS) {
    ++ctx.pos;
    std::optional<Num> rhs = ParseUnary(ctx);
    if (!rhs.has_value()) {
      return std::nullopt;
    }
    return Num{-rhs->value, rhs->error};
  }
  return ParseFactor(ctx);
}

std::optional<Num> ParseTerm(ParserContext& ctx) {
  if (++ctx.operation_count > kMaxOperations) {
    return std::nullopt;
  }
  std::optional<Num> val = ParseUnary(ctx);
  if (!val.has_value()) {
    return std::nullopt;
  }
  while (ctx.pos < ctx.tokens.size()) {
    TokenType op = ctx.tokens[ctx.pos].type;
    if (op != TokenType::TIMES && op != TokenType::DIVIDE &&
        op != TokenType::MOD) {
      break;
    }
    ++ctx.pos;
    std::optional<Num> rhs = ParseUnary(ctx);
    if (!rhs.has_value()) {
      return std::nullopt;
    }
    const double a = val->value;
    const double b = rhs->value;
    const double da = val->error;
    const double db = rhs->error;
    if (op == TokenType::TIMES) {
      const double result = a * b;
      *val = Rounded(result,
                     std::fabs(a) * db + std::fabs(b) * da + da * db);
    } else if (op == TokenType::DIVIDE) {
      if (b == 0.0) {
        return std::nullopt;
      }
      const double result = a / b;
      *val = Rounded(result, (da + std::fabs(result) * db) / std::fabs(b));
    } else if (op == TokenType::MOD) {
      if (b == 0.0) {
        return std::nullopt;
      }
      // fmod itself is exact.
      *val = Num{std::fmod(a, b), da + db * std::fabs(std::trunc(a / b))};
    } else {
      DCHECK(false) << "Unreachable operator in ParseTerm";
      return std::nullopt;
    }
    if (!std::isfinite(val->value)) {
      return std::nullopt;
    }
    NoteValue(ctx, val->value);
  }
  return val;
}

std::optional<Num> ParseExpression(ParserContext& ctx) {
  if (++ctx.operation_count > kMaxOperations) {
    return std::nullopt;
  }
  std::optional<Num> val = ParseTerm(ctx);
  if (!val.has_value()) {
    return std::nullopt;
  }
  while (ctx.pos < ctx.tokens.size()) {
    TokenType op = ctx.tokens[ctx.pos].type;
    if (op != TokenType::PLUS && op != TokenType::MINUS) {
      break;
    }
    ++ctx.pos;
    std::optional<Num> rhs = ParseTerm(ctx);
    if (!rhs.has_value()) {
      return std::nullopt;
    }
    if (op == TokenType::PLUS) {
      *val = Rounded(val->value + rhs->value, val->error + rhs->error);
    } else if (op == TokenType::MINUS) {
      *val = Rounded(val->value - rhs->value, val->error + rhs->error);
    } else {
      DCHECK(false) << "Unreachable operator in ParseExpression";
      return std::nullopt;
    }
    if (!std::isfinite(val->value)) {
      return std::nullopt;
    }
    NoteValue(ctx, val->value);
  }
  return val;
}

}  // namespace

Calculator::Calculator() {
  operator_map_["+"] = TokenType::PLUS;
  operator_map_["-"] = TokenType::MINUS;
  // "ー". It is called cho-ompu, onbiki, bobiki, or "nobashi-bou" casually.
  // It is not a full-width hyphen, and may appear in conversion segments by
  // typing '-' more than one time continuously.
  operator_map_["ー"] = TokenType::MINUS;
  operator_map_["*"] = TokenType::TIMES;
  operator_map_["×"] = TokenType::TIMES;
  operator_map_["/"] = TokenType::DIVIDE;
  operator_map_["・"] = TokenType::DIVIDE;  // "･". Consider it as "/".
  operator_map_["÷"] = TokenType::DIVIDE;
  operator_map_["%"] = TokenType::MOD;
  operator_map_["^"] = TokenType::POW;
  operator_map_["("] = TokenType::LP;
  operator_map_[")"] = TokenType::RP;
  operator_map_["{"] = TokenType::LP;
  operator_map_["}"] = TokenType::RP;
  operator_map_["log"] = TokenType::FUNC_LOG;
  operator_map_["ln"] = TokenType::FUNC_LN;
  operator_map_["exp"] = TokenType::FUNC_EXP;
  operator_map_["sqrt"] = TokenType::FUNC_SQRT;
  operator_map_["√"] = TokenType::FUNC_SQRT;
  operator_map_["sin"] = TokenType::FUNC_SIN;
  operator_map_["cos"] = TokenType::FUNC_COS;
  operator_map_["tan"] = TokenType::FUNC_TAN;
  operator_map_["abs"] = TokenType::FUNC_ABS;
}

std::optional<std::string> Calculator::CalculateString(
    const absl::string_view key) const {
  if (key.empty() || key.size() > kMaxInputLength) {
    LOG(ERROR) << "Key is empty or too long.";
    return std::nullopt;
  }
  std::string normalized_key =
      japanese_util::FullWidthAsciiToHalfWidthAscii(key);

  if (normalized_key.starts_with('=') && normalized_key.ends_with('=')) {
    return std::nullopt;
  }
  absl::string_view expression_body = normalized_key;
  if (!absl::ConsumePrefix(&expression_body, "=") &&
      !absl::ConsumeSuffix(&expression_body, "=")) {
    return std::nullopt;
  }

  std::optional<TokenSequence> tokens = Tokenize(expression_body);
  if (!tokens.has_value()) {
    // normalized_key is not valid sequence of tokens
    return std::nullopt;
  }

  // Calculation fails (nullopt) on a syntax error or an arithmetic error such
  // as overflow, divide-by-zero, etc.
  return CalculateTokens(*tokens);
}

std::optional<Calculator::TokenSequence> Calculator::Tokenize(
    absl::string_view expression_body) const {
  int num_operator = 0;  // Number of operators or functions appeared
  int num_value = 0;     // Number of values appeared

  TokenSequence tokens;
  absl::string_view rest = expression_body;

  while (!rest.empty()) {
    // Skip spaces
    while (!rest.empty() && (rest.front() == ' ' || rest.front() == '\t')) {
      rest.remove_prefix(1);
    }
    if (rest.empty()) {
      break;
    }

    // Read value token
    if (absl::ConsumePrefix(&rest, "π")) {
      tokens.push_back({TokenType::INTEGER, std::numbers::pi});
      ++num_value;
      continue;
    }
    size_t value_len = 0;
    while (value_len < rest.size() &&
           (absl::ascii_isdigit(rest[value_len]) ||
            rest[value_len] == '.')) {
      ++value_len;
    }
    if (value_len > 0) {
      const absl::string_view number_token = rest.substr(0, value_len);
      double value = 0.0;
      if (!NumberUtil::SafeStrToDouble(number_token, &value)) {
        return std::nullopt;
      }
      // Oshiruko: "2.5" or "4503599627370496.5" is not an exact integer,
      // even when the double it rounds to is one. "12.0" is.
      const size_t point = number_token.find('.');
      const bool has_fraction =
          point != absl::string_view::npos &&
          number_token.find_first_of("123456789", point) !=
              absl::string_view::npos;
      tokens.push_back({TokenType::INTEGER, value, !has_fraction});
      ++num_value;
      rest.remove_prefix(value_len);
      continue;
    }

    // Read alphabetical function name or constant token
    if (absl::ascii_isalpha(rest.front())) {
      size_t func_len = 0;
      while (func_len < rest.size() && absl::ascii_isalpha(rest[func_len])) {
        ++func_len;
      }
      std::string name(rest.data(), func_len);
      absl::AsciiStrToLower(&name);
      if (name == "pi") {
        tokens.push_back({TokenType::INTEGER, std::numbers::pi});
        rest.remove_prefix(func_len);
        ++num_value;
        continue;
      }
      const auto func_it = operator_map_.find(name);
      if (func_it != operator_map_.end()) {
        tokens.push_back({func_it->second, 0.0});
        rest.remove_prefix(func_len);
        ++num_operator;
        continue;
      }
      return std::nullopt;
    }

    // Read operator token
    bool matched_operator = false;
    for (size_t length = 1; length <= kMaxLengthOfOperator; ++length) {
      if (length > rest.size()) {
        break;
      }
      const absl::string_view window = rest.substr(0, length);
      const auto op_it = operator_map_.find(window);
      if (op_it == operator_map_.end()) {
        continue;
      }
      tokens.push_back({op_it->second, 0.0});
      rest.remove_prefix(length);
      matched_operator = true;
      // Does not count parenthesis as an operator.
      if ((op_it->second != TokenType::LP) &&
          (op_it->second != TokenType::RP)) {
        ++num_operator;
      }
      break;
    }
    if (matched_operator) {
      continue;
    }

    // Invalid token
    return std::nullopt;
  }

  if (num_operator == 0 || num_value == 0) {
    // Must contain at least one operator and one value.
    return std::nullopt;
  }
  return tokens;
}

std::optional<std::string> Calculator::CalculateTokens(
    const TokenSequence& tokens) const {
  ParserContext ctx{tokens, 0};
  std::optional<Num> result = ParseExpression(ctx);
  if (!result.has_value()) {
    return std::nullopt;
  }
  if (ctx.pos != ctx.tokens.size()) {
    return std::nullopt;
  }
  // Oshiruko: printed here, from what the parse noted (see FormatResult).
  return FormatResult(*result, ctx.exact_integer);
}

}  // namespace mozc
