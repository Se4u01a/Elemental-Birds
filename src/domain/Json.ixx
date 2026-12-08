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
    [[nodiscard]] Array* AsArray() noexcept { return std::get_if<Array>(&storage); }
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

  [[nodiscard]] inline bool operator==(const Value& a, const Value& b) noexcept
  {
    if (a.storage.index() != b.storage.index()) {
      return false;
    }
    if (a.IsNull()) return true;
    if (const auto ba = a.AsBool()) return *ba == *b.AsBool();
    if (const auto na = a.AsNumber()) return *na == *b.AsNumber();
    if (const auto* sa = a.AsString()) return *sa == *b.AsString();
    if (const auto* aa = a.AsArray()) {
      const auto* ab = b.AsArray();
      if (aa->size() != ab->size()) return false;
      for (std::size_t i = 0; i < aa->size(); ++i) {
        if (!((*aa)[i] == (*ab)[i])) return false;
      }
      return true;
    }
    if (const auto* oa = a.AsObject()) {
      const auto* ob = b.AsObject();
      if (oa->size() != ob->size()) return false;
      for (const auto& [k, v] : *oa) {
        const auto it = ob->find(k);
        if (it == ob->end() || !(v == it->second)) return false;
      }
      return true;
    }
    return false;
  }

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

    static void AppendUtf8(std::string& out, std::uint32_t codepoint)
    {
      if (codepoint <= 0x7Fu) {
        out.push_back(static_cast<char>(codepoint));
      } else if (codepoint <= 0x7FFu) {
        out.push_back(static_cast<char>(0xC0u | (codepoint >> 6)));
        out.push_back(static_cast<char>(0x80u | (codepoint & 0x3Fu)));
      } else if (codepoint <= 0xFFFFu) {
        out.push_back(static_cast<char>(0xE0u | (codepoint >> 12)));
        out.push_back(static_cast<char>(0x80u | ((codepoint >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (codepoint & 0x3Fu)));
      } else {
        out.push_back(static_cast<char>(0xF0u | (codepoint >> 18)));
        out.push_back(static_cast<char>(0x80u | ((codepoint >> 12) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | ((codepoint >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (codepoint & 0x3Fu)));
      }
    }

    Result<std::uint32_t> ParseHex4()
    {
      if (pos_ + 4 > input_.size()) {
        return Result<std::uint32_t>::Fail("truncated \\uXXXX escape in JSON string", line_, col_);
      }
      std::uint32_t unit{};
      const auto sv = input_.substr(pos_, 4);
      const auto [ptr, ec] = std::from_chars(sv.data(), sv.data() + sv.size(), unit, 16);
      if (ec != std::errc{} || ptr != sv.data() + sv.size()) {
        return Result<std::uint32_t>::Fail("invalid hex digits in \\uXXXX escape", line_, col_);
      }
      for (int i = 0; i < 4; ++i) {
        Advance();
      }
      return Result<std::uint32_t>::Ok(unit);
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
              auto first = ParseHex4();
              if (!first) {
                return Result<std::string>::Fail(first.error);
              }
              std::uint32_t codepoint = *first;
              if (codepoint >= 0xD800u && codepoint <= 0xDBFFu) {
                // High UTF-16 surrogate must be followed immediately by a low surrogate \uDC00..\uDFFF.
                if (pos_ + 2 > input_.size() || input_[pos_] != '\\' || input_[pos_ + 1] != 'u') {
                  return Result<std::string>::Fail("unpaired high UTF-16 surrogate in JSON string", line_, col_);
                }
                Advance();
                Advance();
                auto second = ParseHex4();
                if (!second) {
                  return Result<std::string>::Fail(second.error);
                }
                if (*second < 0xDC00u || *second > 0xDFFFu) {
                  return Result<std::string>::Fail("invalid low UTF-16 surrogate in JSON string", line_, col_);
                }
                codepoint = 0x10000u + (((codepoint - 0xD800u) << 10) | (*second - 0xDC00u));
              } else if (codepoint >= 0xDC00u && codepoint <= 0xDFFFu) {
                return Result<std::string>::Fail("unpaired low UTF-16 surrogate in JSON string", line_, col_);
              }
              AppendUtf8(out, codepoint);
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

  [[nodiscard]] inline std::string FormatDouble(double value)
  {
    if (!std::isfinite(value)) {
      return "0";
    }
    if (value == 0.0) {
      return "0";
    }
    if (std::abs(value) <= 9007199254740992.0 && std::floor(value) == value) {
      char buf[32]{};
      const auto iv = static_cast<std::int64_t>(value);
      const auto [ptr, ec] = std::to_chars(buf, buf + sizeof(buf), iv);
      if (ec == std::errc{}) {
        return std::string(buf, ptr);
      }
    }
    char buf[64]{};
    const auto [ptr, ec] = std::to_chars(buf, buf + sizeof(buf), value);
    if (ec != std::errc{}) {
      return "0";
    }
    std::string out(buf, ptr);
    if (out == "-0") {
      return "0";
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

  namespace detail
  {
    inline void SerializeValueInto(const Value& val, std::string& out, std::size_t indent, std::size_t indentStep)
    {
      if (val.IsNull()) {
        out += "null";
      } else if (const auto b = val.AsBool()) {
        out += *b ? "true" : "false";
      } else if (const auto n = val.AsNumber()) {
        out += FormatDouble(*n);
      } else if (const auto* s = val.AsString()) {
        out += EscapeString(*s);
      } else if (const auto* arr = val.AsArray()) {
        if (arr->empty()) {
          out += "[]";
          return;
        }
        bool allPrimitive = arr->size() <= 16;
        if (allPrimitive) {
          for (const auto& elem : *arr) {
            if (elem.IsObject() || elem.IsArray()) {
              allPrimitive = false;
              break;
            }
          }
        }
        if (allPrimitive) {
          out.push_back('[');
          for (std::size_t i = 0; i < arr->size(); ++i) {
            if (i > 0) out += ", ";
            SerializeValueInto((*arr)[i], out, indent, indentStep);
          }
          out.push_back(']');
          return;
        }
        out += "[\n";
        const std::size_t childIndent = indent + indentStep;
        for (std::size_t i = 0; i < arr->size(); ++i) {
          out.append(childIndent, ' ');
          SerializeValueInto((*arr)[i], out, childIndent, indentStep);
          if (i + 1 < arr->size()) {
            out.push_back(',');
          }
          out.push_back('\n');
        }
        out.append(indent, ' ');
        out.push_back(']');
      } else if (const auto* obj = val.AsObject()) {
        if (obj->empty()) {
          out += "{}";
          return;
        }
        out += "{\n";
        const std::size_t childIndent = indent + indentStep;
        std::size_t idx = 0;
        const std::size_t count = obj->size();
        for (const auto& [k, v] : *obj) {
          out.append(childIndent, ' ');
          out += EscapeString(k);
          out += ": ";
          SerializeValueInto(v, out, childIndent, indentStep);
          if (++idx < count) {
            out.push_back(',');
          }
          out.push_back('\n');
        }
        out.append(indent, ' ');
        out.push_back('}');
      }
    }
  }  // namespace detail

  [[nodiscard]] inline std::string Serialize(const Value& value, std::size_t indentStep = 2)
  {
    std::string out;
    out.reserve(512);
    detail::SerializeValueInto(value, out, 0, indentStep);
    out.push_back('\n');
    return out;
  }
}
