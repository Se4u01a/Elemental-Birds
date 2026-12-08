module;

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

export module Firebird.Json;

export namespace Firebird::Json
{
  inline constexpr std::size_t kMaxJsonDepth = 32;

  struct Error
  {
    std::string message{};
    std::size_t line{ 1 };
    std::size_t column{ 1 };
  };

  template <class T>
  struct Result
  {
    std::optional<T> value{};
    Error            error{};

    [[nodiscard]] explicit operator bool() const noexcept { return value.has_value(); }
    [[nodiscard]] T& operator*() noexcept { return *value; }
    [[nodiscard]] const T& operator*() const noexcept { return *value; }
    [[nodiscard]] T* operator->() noexcept { return &*value; }
    [[nodiscard]] const T* operator->() const noexcept { return &*value; }

    static Result Ok(T v) { return { std::move(v), {} }; }
    static Result Fail(Error e) { return { std::nullopt, std::move(e) }; }
    static Result Fail(std::string msg, std::size_t line = 1, std::size_t col = 1)
    {
      return { std::nullopt, Error{ std::move(msg), line, col } };
    }
  };

  struct Value;
  using Array = std::vector<Value>;
  using Object = std::map<std::string, Value, std::less<>>;

  struct Value
  {
    using Storage = std::variant<std::nullptr_t, bool, double, std::string, Array, Object>;
    Storage storage{ nullptr };

    [[nodiscard]] bool IsNull() const noexcept { return std::holds_alternative<std::nullptr_t>(storage); }
    [[nodiscard]] bool IsObject() const noexcept { return std::holds_alternative<Object>(storage); }
    [[nodiscard]] bool IsArray() const noexcept { return std::holds_alternative<Array>(storage); }
    [[nodiscard]] bool IsString() const noexcept { return std::holds_alternative<std::string>(storage); }
    [[nodiscard]] bool IsNumber() const noexcept { return std::holds_alternative<double>(storage); }
    [[nodiscard]] bool IsBool() const noexcept { return std::holds_alternative<bool>(storage); }

    [[nodiscard]] const Object* AsObject() const noexcept { return std::get_if<Object>(&storage); }
    [[nodiscard]] Object* AsObject() noexcept { return std::get_if<Object>(&storage); }
    [[nodiscard]] const Array* AsArray() const noexcept { return std::get_if<Array>(&storage); }
    [[nodiscard]] const std::string* AsString() const noexcept { return std::get_if<std::string>(&storage); }
    [[nodiscard]] std::optional<double> AsNumber() const noexcept
    {
      if (const auto* n = std::get_if<double>(&storage)) {
        return *n;
      }
      return std::nullopt;
    }
    [[nodiscard]] std::optional<bool> AsBool() const noexcept
    {
      if (const auto* b = std::get_if<bool>(&storage)) {
        return *b;
      }
      return std::nullopt;
    }
  };

  [[nodiscard]] inline std::string_view Trim(std::string_view text) noexcept
  {
    const auto first = text.find_first_not_of(" \t\r\n");
    if (first == text.npos) {
      return {};
    }
    const auto last = text.find_last_not_of(" \t\r\n");
    return text.substr(first, last - first + 1);
  }

  [[nodiscard]] inline bool EndsWithIgnoreCase(std::string_view value, std::string_view suffix) noexcept
  {
    if (value.size() < suffix.size()) {
      return false;
    }
    const auto offset = value.size() - suffix.size();
    for (std::size_t i = 0; i < suffix.size(); ++i) {
      const auto a = static_cast<unsigned char>(value[offset + i]);
      const auto b = static_cast<unsigned char>(suffix[i]);
      if (std::tolower(a) != std::tolower(b)) {
        return false;
      }
    }
    return true;
  }

  class Parser
  {
  public:
    explicit Parser(std::string_view input) noexcept : input_(input) {}

    [[nodiscard]] Result<Value> ParseRoot()
    {
      SkipWhitespace();
      auto value = ParseValue(0);
      if (!value) {
        return value;
      }
      SkipWhitespace();
      if (pos_ != input_.size()) {
        return Fail("unexpected trailing characters after JSON root");
      }
      return value;
    }

  private:
    Result<Value> Fail(std::string message) const
    {
      return Result<Value>::Fail(Error{ std::move(message), line_, col_ });
    }

    char Peek() const noexcept
    {
      return pos_ < input_.size() ? input_[pos_] : '\0';
    }

    char Advance() noexcept
    {
      const char ch = input_[pos_++];
      if (ch == '\n') {
        ++line_;
        col_ = 1;
      } else {
        ++col_;
      }
      return ch;
    }

    void SkipWhitespace() noexcept
    {
      while (pos_ < input_.size()) {
        const char ch = input_[pos_];
        if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n') {
          Advance();
        } else {
          break;
        }
      }
    }

    Result<Value> ParseValue(std::size_t depth)
    {
      if (depth > kMaxJsonDepth) {
        return Fail("JSON nesting depth exceeds limit");
      }
      SkipWhitespace();
      if (pos_ >= input_.size()) {
        return Fail("unexpected end of JSON input");
      }
      switch (Peek()) {
        case '{':
          return ParseObject(depth + 1);
        case '[':
          return ParseArray(depth + 1);
        case '"': {
          auto s = ParseString();
          if (!s) {
            return Result<Value>::Fail(s.error);
          }
          return Result<Value>::Ok(Value{ std::move(*s) });
        }
        case 't':
          return ParseLiteral("true", Value{ true });
        case 'f':
          return ParseLiteral("false", Value{ false });
        case 'n':
          return ParseLiteral("null", Value{ nullptr });
        default:
          if (Peek() == '-' || (Peek() >= '0' && Peek() <= '9')) {
            return ParseNumber();
          }
          return Fail("unexpected token in JSON value");
      }
    }

    Result<Value> ParseLiteral(std::string_view lit, Value result)
    {
      if (input_.substr(pos_, lit.size()) != lit) {
        return Fail("invalid JSON literal");
      }
      for (std::size_t i = 0; i < lit.size(); ++i) {
        Advance();
      }
      return Result<Value>::Ok(std::move(result));
    }

    Result<std::string> ParseString()
    {
      if (Peek() != '"') {
        return Result<std::string>::Fail("expected opening quote for string", line_, col_);
      }
      Advance();
      std::string out;
      while (pos_ < input_.size()) {
        const char ch = Advance();
        if (ch == '"') {
          return Result<std::string>::Ok(std::move(out));
        }
        if (static_cast<unsigned char>(ch) < 0x20u) {
          return Result<std::string>::Fail("unescaped control character in JSON string", line_, col_);
        }
        if (ch == '\\') {
          if (pos_ >= input_.size()) {
            return Result<std::string>::Fail("unterminated escape sequence in JSON string", line_, col_);
          }
          const char esc = Advance();
          switch (esc) {
            case '"': out.push_back('"'); break;
            case '\\': out.push_back('\\'); break;
            case '/': out.push_back('/'); break;
            case 'b': out.push_back('\b'); break;
            case 'f': out.push_back('\f'); break;
            case 'n': out.push_back('\n'); break;
            case 'r': out.push_back('\r'); break;
            case 't': out.push_back('\t'); break;
            case 'u': {
              if (pos_ + 4 > input_.size()) {
                return Result<std::string>::Fail("truncated \\uXXXX escape in JSON string", line_, col_);
              }
              std::uint32_t codepoint{};
              const auto sv = input_.substr(pos_, 4);
              const auto [ptr, ec] = std::from_chars(sv.data(), sv.data() + sv.size(), codepoint, 16);
              if (ec != std::errc{} || ptr != sv.data() + sv.size()) {
                return Result<std::string>::Fail("invalid hex digits in \\uXXXX escape", line_, col_);
              }
              for (int i = 0; i < 4; ++i) {
                Advance();
              }
              if (codepoint <= 0x7Fu) {
                out.push_back(static_cast<char>(codepoint));
              } else if (codepoint <= 0x7FFu) {
                out.push_back(static_cast<char>(0xC0u | (codepoint >> 6)));
                out.push_back(static_cast<char>(0x80u | (codepoint & 0x3Fu)));
              } else {
                out.push_back(static_cast<char>(0xE0u | (codepoint >> 12)));
                out.push_back(static_cast<char>(0x80u | ((codepoint >> 6) & 0x3Fu)));
                out.push_back(static_cast<char>(0x80u | (codepoint & 0x3Fu)));
              }
              break;
            }
            default:
              return Result<std::string>::Fail("invalid escape sequence in JSON string", line_, col_);
          }
        } else {
          out.push_back(ch);
        }
      }
      return Result<std::string>::Fail("unterminated JSON string", line_, col_);
    }

    Result<Value> ParseNumber()
    {
      const std::size_t start = pos_;
      if (Peek() == '-') {
        Advance();
      }
      if (pos_ >= input_.size()) {
        return Fail("incomplete JSON number");
      }
      if (Peek() == '0') {
        Advance();
      } else if (Peek() >= '1' && Peek() <= '9') {
        while (pos_ < input_.size() && Peek() >= '0' && Peek() <= '9') {
          Advance();
        }
      } else {
        return Fail("invalid integer part in JSON number");
      }

      if (Peek() == '.') {
        Advance();
        if (pos_ >= input_.size() || Peek() < '0' || Peek() > '9') {
          return Fail("invalid fractional part in JSON number");
        }
        while (pos_ < input_.size() && Peek() >= '0' && Peek() <= '9') {
          Advance();
        }
      }

      if (Peek() == 'e' || Peek() == 'E') {
        Advance();
        if (Peek() == '+' || Peek() == '-') {
          Advance();
        }
        if (pos_ >= input_.size() || Peek() < '0' || Peek() > '9') {
          return Fail("invalid exponent in JSON number");
        }
        while (pos_ < input_.size() && Peek() >= '0' && Peek() <= '9') {
          Advance();
        }
      }

      const std::string_view slice = input_.substr(start, pos_ - start);
      double value{};
      const auto [ptr, ec] = std::from_chars(slice.data(), slice.data() + slice.size(), value);
      if (ec != std::errc{} || ptr != slice.data() + slice.size() || !std::isfinite(value)) {
        return Fail("number out of range in JSON");
      }
      return Result<Value>::Ok(Value{ value });
    }

    Result<Value> ParseArray(std::size_t depth)
    {
      Advance();  // '['
      Array arr;
      SkipWhitespace();
      if (Peek() == ']') {
        Advance();
        return Result<Value>::Ok(Value{ std::move(arr) });
      }
      while (true) {
        auto elem = ParseValue(depth);
        if (!elem) {
          return elem;
        }
        arr.push_back(std::move(*elem));
        SkipWhitespace();
        if (Peek() == ',') {
          Advance();
          continue;
        }
        if (Peek() == ']') {
          Advance();
          return Result<Value>::Ok(Value{ std::move(arr) });
        }
        return Fail("expected ',' or ']' in JSON array");
      }
    }

    Result<Value> ParseObject(std::size_t depth)
    {
      Advance();  // '{'
      Object obj;
      SkipWhitespace();
      if (Peek() == '}') {
        Advance();
        return Result<Value>::Ok(Value{ std::move(obj) });
      }
      while (true) {
        SkipWhitespace();
        auto key = ParseString();
        if (!key) {
          return Result<Value>::Fail(key.error);
        }
        SkipWhitespace();
        if (Peek() != ':') {
          return Fail("expected ':' after JSON object key");
        }
        Advance();
        auto val = ParseValue(depth);
        if (!val) {
          return val;
        }
        obj.insert_or_assign(std::move(*key), std::move(*val));
        SkipWhitespace();
        if (Peek() == ',') {
          Advance();
          continue;
        }
        if (Peek() == '}') {
          Advance();
          return Result<Value>::Ok(Value{ std::move(obj) });
        }
        return Fail("expected ',' or '}' in JSON object");
      }
    }

    std::string_view input_;
    std::size_t      pos_{};
    std::size_t      line_{ 1 };
    std::size_t      col_{ 1 };
  };

  [[nodiscard]] inline Result<Value> Parse(std::string_view text)
  {
    Parser parser(text);
    return parser.ParseRoot();
  }

  // Deep-merges overlay into base: nested objects merge recursively; arrays and primitives replace.
  inline void MergeObjects(Object& target, const Object& overlay, std::size_t depth = 0)
  {
    if (depth > kMaxJsonDepth) {
      return;
    }
    for (const auto& [key, val] : overlay) {
      if (key == "extends") {
        continue;
      }
      if (const auto* overlaySub = val.AsObject()) {
        if (auto it = target.find(key); it != target.end()) {
          if (auto* targetSub = it->second.AsObject()) {
            MergeObjects(*targetSub, *overlaySub, depth + 1);
            continue;
          }
        }
      }
      target.insert_or_assign(key, val);
    }
  }

  [[nodiscard]] inline std::string EscapeString(std::string_view text)
  {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(text.size() + 2);
    out.push_back('"');
    for (const char ch : text) {
      switch (ch) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default: {
          const auto u = static_cast<unsigned char>(ch);
          if (u < 0x20u) {
            out += "\\u00";
            out.push_back(kHex[(u >> 4) & 0x0Fu]);
            out.push_back(kHex[u & 0x0Fu]);
          } else {
            out.push_back(ch);
          }
          break;
        }
      }
    }
    out.push_back('"');
    return out;
  }

  [[nodiscard]] inline std::string FormatFloat(float value, int precision = 3)
  {
    if (!std::isfinite(value)) {
      return "0.0";
    }
    if (std::abs(value) < 0.00005f) {
      value = 0.0f;
    }
    char buf[64]{};
    const auto [ptr, ec] = std::to_chars(buf, buf + sizeof(buf), value, std::chars_format::fixed, precision);
    if (ec != std::errc{}) {
      return "0.0";
    }
    std::string out(buf, ptr);
    if (const auto dot = out.find('.'); dot != std::string::npos) {
      while (out.size() > dot + 2 && out.back() == '0') {
        out.pop_back();
      }
    }
    if (out == "-0.0") {
      return "0.0";
    }
    return out;
  }

  [[nodiscard]] inline std::string FormatUint(std::uint32_t value)
  {
    char buf[32]{};
    const auto [ptr, ec] = std::to_chars(buf, buf + sizeof(buf), value);
    if (ec != std::errc{}) {
      return "0";
    }
    return std::string(buf, ptr);
  }
}
