module;

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <limits>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

export module Firebird.Config;
import Firebird.FlightMath;
import Firebird.Coverage;
import Firebird.Navigation;
import Firebird.ProjectileModes;

export namespace Firebird::Config
{
  struct ConfigError
  {
    std::string message;
    std::size_t line{ 1 };
    std::size_t column{ 1 };
  };

  struct FormSpec
  {
    std::string   plugin;
    std::uint32_t localFormId{};

    bool operator==(const FormSpec&) const = default;
  };

  enum class CasterFilter : std::uint8_t
  {
    Both = 0,
    Player,
    NPC
  };

  enum class TargetMode : std::uint8_t
  {
    NearestHostile = 0,
    Nearest
  };

  struct FireTrailConfig
  {
    bool                    enabled{ false };
    std::optional<FormSpec> spell;
    float                   stepDistance{ 140.0f };
    std::uint32_t           maxDrops{ 0 };  // 0 = unlimited drops for entire flight
  };

  struct GhostTrailConfig
  {
    bool                      enabled{ false };
    bool                      hideBaseMesh{ false };
    Coverage::GhostTrailMode  mode{ Coverage::GhostTrailMode::SmoothPhantom };
    float                     interval{ 0.055f };
    float                     lifetime{ 0.45f };
    std::uint32_t             poolSlots{ 16 };
    std::uint32_t             phantomCount{ 3 };
    float                     phantomBaseDelay{ 0.045f };
    float                     phantomDelayStep{ 0.050f };
    float                     phantomFadeOut{ 0.30f };
    Coverage::CoolingGradient gradient{};
  };

  struct WingAnimationConfig
  {
    bool                   configured{ false };
    Flight::WingFlapParams params{};
    std::string            bodyNode{ "BirdOPreyBody01" };
    std::string            leftInnerNode{ "bopWingL05" };
    std::string            leftOuterNode{ "bopWingL06" };
    std::string            rightInnerNode{ "bopWingR05" };
    std::string            rightOuterNode{ "bopWingR06" };
  };

  struct NodeAnimationConfig
  {
    std::string           node;
    Flight::RotationAxis  axis{ Flight::RotationAxis::Y };
    float                 frequencyHz{ 1.0f };
    std::optional<float>  amplitudeDeg;
    std::vector<float>    samplesDeg{};
  };

  struct ProjectileProfile
  {
    FormSpec                    projectile;
    CasterFilter                casterFilter{ CasterFilter::Both };
    TargetMode                  targetMode{ TargetMode::NearestHostile };
    Flight::FlightParams        flight{};
    FireTrailConfig             fireTrail{};
    GhostTrailConfig            ghostTrail{};
    WingAnimationConfig         wingAnimation{};
    Navigation::AvoidanceParams avoidance{};
    std::vector<NodeAnimationConfig> nodeAnimations;
  };

  struct GlobalLimits
  {
    std::uint32_t maxActiveBirds{ 16 };
    std::uint32_t maxPlayerPatrols{ 6 };
    std::uint32_t slotsPerProjectile{ 16 };
    std::uint32_t totalSlots{ 64 };
    std::uint32_t clonesPerFrame{ 1 };
    float         cloneBudgetMs{ 4.0f };
    float         idlePoolSeconds{ 15.0f };
    bool          verboseLog{ false };
  };

  struct IniParseResult
  {
    GlobalLimits             limits{};
    std::vector<std::string> warnings;
  };

  namespace detail
  {
    constexpr std::size_t kMaxJsonDepth = 32;

    struct JsonValue;
    using JsonArray = std::vector<JsonValue>;
    using JsonObject = std::map<std::string, JsonValue, std::less<>>;

    struct JsonValue
    {
      using Storage = std::variant<std::nullptr_t, bool, double, std::string, JsonArray, JsonObject>;
      Storage storage{ nullptr };

      [[nodiscard]] bool IsObject() const noexcept { return std::holds_alternative<JsonObject>(storage); }
      [[nodiscard]] bool IsArray() const noexcept { return std::holds_alternative<JsonArray>(storage); }
      [[nodiscard]] bool IsString() const noexcept { return std::holds_alternative<std::string>(storage); }
      [[nodiscard]] bool IsNumber() const noexcept { return std::holds_alternative<double>(storage); }
      [[nodiscard]] bool IsBool() const noexcept { return std::holds_alternative<bool>(storage); }

      [[nodiscard]] const JsonObject* AsObject() const noexcept { return std::get_if<JsonObject>(&storage); }
      [[nodiscard]] const JsonArray*  AsArray() const noexcept { return std::get_if<JsonArray>(&storage); }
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

    inline std::string_view Trim(std::string_view text) noexcept
    {
      const auto first = text.find_first_not_of(" \t\r\n");
      if (first == text.npos) {
        return {};
      }
      const auto last = text.find_last_not_of(" \t\r\n");
      return text.substr(first, last - first + 1);
    }

    inline bool EndsWithIgnoreCase(std::string_view value, std::string_view suffix) noexcept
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

    class JsonParser
    {
    public:
      explicit JsonParser(std::string_view input) noexcept : input_(input) {}

      std::expected<JsonValue, ConfigError> ParseRoot()
      {
        SkipWhitespace();
        auto value = ParseValue(0);
        if (!value) {
          return std::unexpected(value.error());
        }
        SkipWhitespace();
        if (pos_ != input_.size()) {
          return Error("unexpected trailing characters after JSON root");
        }
        return value;
      }

    private:
      std::unexpected<ConfigError> Error(std::string message) const
      {
        return std::unexpected(ConfigError{ std::move(message), line_, col_ });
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

      std::expected<JsonValue, ConfigError> ParseValue(std::size_t depth)
      {
        if (depth > kMaxJsonDepth) {
          return Error("JSON nesting depth exceeds limit");
        }
        SkipWhitespace();
        if (pos_ >= input_.size()) {
          return Error("unexpected end of JSON input");
        }
        switch (Peek()) {
          case '{':
            return ParseObject(depth + 1);
          case '[':
            return ParseArray(depth + 1);
          case '"': {
            auto s = ParseString();
            if (!s) {
              return std::unexpected(s.error());
            }
            return JsonValue{ std::move(*s) };
          }
          case 't':
            return ParseLiteral("true", JsonValue{ true });
          case 'f':
            return ParseLiteral("false", JsonValue{ false });
          case 'n':
            return ParseLiteral("null", JsonValue{ nullptr });
          default:
            if (Peek() == '-' || (Peek() >= '0' && Peek() <= '9')) {
              return ParseNumber();
            }
            return Error("unexpected token in JSON value");
        }
      }

      std::expected<JsonValue, ConfigError> ParseLiteral(std::string_view lit, JsonValue result)
      {
        if (input_.substr(pos_, lit.size()) != lit) {
          return Error("invalid JSON literal");
        }
        for (std::size_t i = 0; i < lit.size(); ++i) {
          Advance();
        }
        return result;
      }

      std::expected<std::string, ConfigError> ParseString()
      {
        if (Peek() != '"') {
          return Error("expected opening quote for string");
        }
        Advance();
        std::string out;
        while (pos_ < input_.size()) {
          const char ch = Advance();
          if (ch == '"') {
            return out;
          }
          if (static_cast<unsigned char>(ch) < 0x20u) {
            return Error("unescaped control character in JSON string");
          }
          if (ch == '\\') {
            if (pos_ >= input_.size()) {
              return Error("unterminated escape sequence in JSON string");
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
                  return Error("truncated \\uXXXX escape in JSON string");
                }
                std::uint32_t codepoint{};
                const auto sv = input_.substr(pos_, 4);
                const auto [ptr, ec] = std::from_chars(sv.data(), sv.data() + sv.size(), codepoint, 16);
                if (ec != std::errc{} || ptr != sv.data() + sv.size()) {
                  return Error("invalid hex digits in \\uXXXX escape");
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
                return Error("invalid escape sequence in JSON string");
            }
          } else {
            out.push_back(ch);
          }
        }
        return Error("unterminated JSON string");
      }

      std::expected<JsonValue, ConfigError> ParseNumber()
      {
        const std::size_t start = pos_;
        if (Peek() == '-') {
          Advance();
        }
        if (pos_ >= input_.size()) {
          return Error("incomplete JSON number");
        }
        if (Peek() == '0') {
          Advance();
        } else if (Peek() >= '1' && Peek() <= '9') {
          while (pos_ < input_.size() && Peek() >= '0' && Peek() <= '9') {
            Advance();
          }
        } else {
          return Error("invalid integer part in JSON number");
        }

        if (Peek() == '.') {
          Advance();
          if (pos_ >= input_.size() || Peek() < '0' || Peek() > '9') {
            return Error("invalid fractional part in JSON number");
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
            return Error("invalid exponent in JSON number");
          }
          while (pos_ < input_.size() && Peek() >= '0' && Peek() <= '9') {
            Advance();
          }
        }

        const std::string_view slice = input_.substr(start, pos_ - start);
        double value{};
        const auto [ptr, ec] = std::from_chars(slice.data(), slice.data() + slice.size(), value);
        if (ec != std::errc{} || ptr != slice.data() + slice.size() || !std::isfinite(value)) {
          return Error("number out of range in JSON");
        }
        return JsonValue{ value };
      }

      std::expected<JsonValue, ConfigError> ParseArray(std::size_t depth)
      {
        Advance();  // '['
        JsonArray arr;
        SkipWhitespace();
        if (Peek() == ']') {
          Advance();
          return JsonValue{ std::move(arr) };
        }
        while (true) {
          auto elem = ParseValue(depth);
          if (!elem) {
            return std::unexpected(elem.error());
          }
          arr.push_back(std::move(*elem));
          SkipWhitespace();
          if (Peek() == ',') {
            Advance();
            continue;
          }
          if (Peek() == ']') {
            Advance();
            return JsonValue{ std::move(arr) };
          }
          return Error("expected ',' or ']' in JSON array");
        }
      }

      std::expected<JsonValue, ConfigError> ParseObject(std::size_t depth)
      {
        Advance();  // '{'
        JsonObject obj;
        SkipWhitespace();
        if (Peek() == '}') {
          Advance();
          return JsonValue{ std::move(obj) };
        }
        while (true) {
          SkipWhitespace();
          auto key = ParseString();
          if (!key) {
            return std::unexpected(key.error());
          }
          SkipWhitespace();
          if (Peek() != ':') {
            return Error("expected ':' after JSON object key");
          }
          Advance();
          auto val = ParseValue(depth);
          if (!val) {
            return std::unexpected(val.error());
          }
          obj.insert_or_assign(std::move(*key), std::move(*val));
          SkipWhitespace();
          if (Peek() == ',') {
            Advance();
            continue;
          }
          if (Peek() == '}') {
            Advance();
            return JsonValue{ std::move(obj) };
          }
          return Error("expected ',' or '}' in JSON object");
        }
      }

      std::string_view input_;
      std::size_t      pos_{};
      std::size_t      line_{ 1 };
      std::size_t      col_{ 1 };
    };

    inline std::expected<float, ConfigError> ReadFloat(
      const JsonObject& obj,
      std::string_view  key,
      float             defaultValue,
      float             minVal,
      float             maxVal)
    {
      const auto it = obj.find(key);
      if (it == obj.end()) {
        return defaultValue;
      }
      const auto num = it->second.AsNumber();
      if (!num || !std::isfinite(*num)) {
        return std::unexpected(ConfigError{ "field '" + std::string(key) + "' must be a finite number" });
      }
      const auto val = static_cast<float>(*num);
      if (val < minVal || val > maxVal) {
        return std::unexpected(ConfigError{ "field '" + std::string(key) + "' is out of allowed range" });
      }
      return val;
    }

    inline std::expected<std::uint32_t, ConfigError> ReadUint(
      const JsonObject& obj,
      std::string_view  key,
      std::uint32_t     defaultValue,
      std::uint32_t     minVal,
      std::uint32_t     maxVal)
    {
      const auto it = obj.find(key);
      if (it == obj.end()) {
        return defaultValue;
      }
      const auto num = it->second.AsNumber();
      if (!num || !std::isfinite(*num) || *num < 0.0 || std::floor(*num) != *num) {
        return std::unexpected(ConfigError{ "field '" + std::string(key) + "' must be a non-negative integer" });
      }
      if (*num > static_cast<double>(maxVal) || *num < static_cast<double>(minVal)) {
        return std::unexpected(ConfigError{ "field '" + std::string(key) + "' is out of allowed range" });
      }
      return static_cast<std::uint32_t>(*num);
    }

    inline std::expected<bool, ConfigError> ReadBool(
      const JsonObject& obj,
      std::string_view  key,
      bool              defaultValue)
    {
      const auto it = obj.find(key);
      if (it == obj.end()) {
        return defaultValue;
      }
      const auto b = it->second.AsBool();
      if (!b) {
        return std::unexpected(ConfigError{ "field '" + std::string(key) + "' must be a boolean" });
      }
      return *b;
    }

    inline std::expected<std::string, ConfigError> ReadString(
      const JsonObject& obj,
      std::string_view  key,
      std::string_view  defaultValue)
    {
      const auto it = obj.find(key);
      if (it == obj.end()) {
        return std::string(defaultValue);
      }
      const auto* s = it->second.AsString();
      if (!s) {
        return std::unexpected(ConfigError{ "field '" + std::string(key) + "' must be a string" });
      }
      return *s;
    }

    inline std::expected<Coverage::ColorRGBA, ConfigError> ReadColor(
      const JsonObject&          obj,
      std::string_view           key,
      const Coverage::ColorRGBA& defaultValue)
    {
      const auto it = obj.find(key);
      if (it == obj.end()) {
        return defaultValue;
      }
      const auto* arr = it->second.AsArray();
      if (!arr || arr->size() != 4) {
        return std::unexpected(ConfigError{ "field '" + std::string(key) + "' must be a 4-element RGBA array" });
      }
      std::array<float, 4> c{};
      for (std::size_t i = 0; i < 4; ++i) {
        const auto num = (*arr)[i].AsNumber();
        if (!num || !std::isfinite(*num) || *num < 0.0 || *num > 1.0) {
          return std::unexpected(ConfigError{ "color channel in '" + std::string(key) + "' must be in [0.0, 1.0]" });
        }
        c[i] = static_cast<float>(*num);
      }
      return Coverage::ColorRGBA{ c[0], c[1], c[2], c[3] };
    }

    inline std::string EscapeJsonString(std::string_view text)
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

    inline std::string FormatFloat(float value, int precision = 3)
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

    inline std::string FormatUint(std::uint32_t value)
    {
      char buf[32]{};
      const auto [ptr, ec] = std::to_chars(buf, buf + sizeof(buf), value);
      if (ec != std::errc{}) {
        return "0";
      }
      return std::string(buf, ptr);
    }

    inline std::string_view CasterFilterToString(CasterFilter filter) noexcept
    {
      switch (filter) {
        case CasterFilter::Player: return "Player";
        case CasterFilter::NPC: return "NPC";
        default: return "Both";
      }
    }

    inline std::string_view TargetModeToString(TargetMode mode) noexcept
    {
      switch (mode) {
        case TargetMode::Nearest: return "Nearest";
        default: return "NearestHostile";
      }
    }

    inline std::string_view PlayerFlightModeToString(Flight::PlayerFlightMode mode) noexcept
    {
      switch (mode) {
        case Flight::PlayerFlightMode::Combat: return "Combat";
        case Flight::PlayerFlightMode::Patrol: return "Patrol";
        default: return "Timed";
      }
    }

    inline std::expected<Flight::PlayerFlightMode, ConfigError> ReadPlayerFlightMode(const JsonObject& flight)
    {
      const auto it = flight.find("playerFlightMode");
      if (it == flight.end()) {
        const auto legacy = ReadBool(flight, "continueInPlayerCombat", false);
        if (!legacy) return std::unexpected(legacy.error());
        return *legacy ? Flight::PlayerFlightMode::Combat : Flight::PlayerFlightMode::Timed;
      }
      const auto* mode = it->second.AsString();
      if (!mode) {
        return std::unexpected(ConfigError{ "field 'playerFlightMode' must be a string" });
      }
      if (*mode == "Timed") return Flight::PlayerFlightMode::Timed;
      if (*mode == "Combat") return Flight::PlayerFlightMode::Combat;
      if (*mode == "Patrol") return Flight::PlayerFlightMode::Patrol;
      return std::unexpected(ConfigError{ "unknown 'playerFlightMode' value: " + *mode });
    }

    inline std::string_view GhostTrailModeToString(Coverage::GhostTrailMode mode) noexcept
    {
      switch (mode) {
        case Coverage::GhostTrailMode::SmoothPhantom:
          return "SmoothPhantom";
        case Coverage::GhostTrailMode::Stepped:
        default:
          return "Stepped";
      }
    }

    inline std::expected<Flight::RotationAxis, ConfigError> ReadRotationAxis(
      const JsonObject& obj,
      std::string_view section,
      Flight::RotationAxis fallback)
    {
      const auto it = obj.find("axis");
      if (it == obj.end()) {
        return fallback;
      }
      const auto* axis = it->second.AsString();
      if (!axis) {
        return std::unexpected(ConfigError{ "'" + std::string(section) + ".axis' must be a string" });
      }
      if (*axis == "X" || *axis == "x") return Flight::RotationAxis::X;
      if (*axis == "Y" || *axis == "y") return Flight::RotationAxis::Y;
      if (*axis == "Z" || *axis == "z") return Flight::RotationAxis::Z;
      return std::unexpected(ConfigError{ "unknown '" + std::string(section) + ".axis' value: " + *axis });
    }

    inline std::string_view RotationAxisToString(Flight::RotationAxis axis) noexcept
    {
      switch (axis) {
        case Flight::RotationAxis::X: return "X";
        case Flight::RotationAxis::Z: return "Z";
        default: return "Y";
      }
    }
  }  // namespace detail

  inline std::string FormatFormSpec(const FormSpec& spec)
  {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out = spec.plugin;
    out += "|0x";
    const std::uint32_t id = spec.localFormId & 0x00FFFFFFu;
    for (int shift = 20; shift >= 0; shift -= 4) {
      out.push_back(kHex[(id >> shift) & 0x0Fu]);
    }
    return out;
  }

  inline std::expected<FormSpec, ConfigError> ParseFormSpec(std::string_view spec)
  {
    const auto sep = spec.find('|');
    if (sep == spec.npos) {
      return std::unexpected(ConfigError{ "FormSpec must use 'Plugin.esp|0xFormID' format" });
    }
    const auto plugin = detail::Trim(spec.substr(0, sep));
    auto idText = detail::Trim(spec.substr(sep + 1));
    if (plugin.empty() ||
        !(detail::EndsWithIgnoreCase(plugin, ".esp") ||
          detail::EndsWithIgnoreCase(plugin, ".esm") ||
          detail::EndsWithIgnoreCase(plugin, ".esl"))) {
      return std::unexpected(ConfigError{ "FormSpec plugin name must end with .esp, .esm, or .esl" });
    }
    if (idText.empty()) {
      return std::unexpected(ConfigError{ "FormSpec is missing FormID" });
    }

    int base = 16;
    if (idText.size() >= 2 && idText[0] == '0' && (idText[1] == 'x' || idText[1] == 'X')) {
      idText.remove_prefix(2);
    } else {
      base = 16;  // FormIDs in Skyrim configs are hex even without 0x prefix.
    }
    if (idText.empty()) {
      return std::unexpected(ConfigError{ "FormSpec has empty hex FormID" });
    }

    std::uint32_t formId{};
    const auto [ptr, ec] = std::from_chars(idText.data(), idText.data() + idText.size(), formId, base);
    if (ec != std::errc{} || ptr != idText.data() + idText.size() || formId == 0 || formId > 0x00FFFFFFu) {
      return std::unexpected(ConfigError{ "FormSpec local FormID must be in 0x000001..0x00FFFFFF" });
    }
    return FormSpec{ std::string(plugin), formId };
  }

  inline std::expected<std::vector<ProjectileProfile>, ConfigError> ParseProfilesJson(std::string_view jsonText)
  {
    detail::JsonParser parser(jsonText);
    auto rootVal = parser.ParseRoot();
    if (!rootVal) {
      return std::unexpected(rootVal.error());
    }
    const auto* rootObj = rootVal->AsObject();
    if (!rootObj) {
      return std::unexpected(ConfigError{ "JSON root must be an object" });
    }

    if (const auto version = rootObj->find("schemaVersion"); version != rootObj->end() &&
        version->second.AsNumber() != 1.0) {
      return std::unexpected(ConfigError{ "unsupported projectile profile schemaVersion" });
    }
    const auto projIt = rootObj->find("projectiles");
    if (projIt == rootObj->end() || !projIt->second.IsArray()) {
      return std::unexpected(ConfigError{ "JSON root must contain a 'projectiles' array" });
    }

    const auto& items = *projIt->second.AsArray();
    std::vector<ProjectileProfile> profiles;
    profiles.reserve(items.size());

    for (std::size_t idx = 0; idx < items.size(); ++idx) {
      const auto* entry = items[idx].AsObject();
      if (!entry) {
        return std::unexpected(ConfigError{ "each element of 'projectiles' must be an object" });
      }

      const auto idIt = entry->find("projectile");
      if (idIt == entry->end() || !idIt->second.IsString()) {
        return std::unexpected(ConfigError{ "projectile profile requires string 'projectile'" });
      }
      auto formSpec = ParseFormSpec(*idIt->second.AsString());
      if (!formSpec) {
        return std::unexpected(formSpec.error());
      }

      ProjectileProfile profile{};
      profile.projectile = std::move(*formSpec);

      if (const auto cfIt = entry->find("casterFilter"); cfIt != entry->end()) {
        const auto* cfStr = cfIt->second.AsString();
        if (!cfStr) {
          return std::unexpected(ConfigError{ "'casterFilter' must be a string" });
        }
        if (*cfStr == "Both") {
          profile.casterFilter = CasterFilter::Both;
        } else if (*cfStr == "Player") {
          profile.casterFilter = CasterFilter::Player;
        } else if (*cfStr == "NPC") {
          profile.casterFilter = CasterFilter::NPC;
        } else {
          return std::unexpected(ConfigError{ "unknown 'casterFilter' value: " + *cfStr });
        }
      }

      if (const auto flightIt = entry->find("flight"); flightIt != entry->end()) {
        const auto* flightObj = flightIt->second.AsObject();
        if (!flightObj) {
          return std::unexpected(ConfigError{ "'flight' must be an object" });
        }
        auto gravity = detail::ReadFloat(*flightObj, "gravityScale", profile.flight.gravityScale, 0.0f, 10.0f);
        if (!gravity) return std::unexpected(gravity.error());
        auto launchDelay = detail::ReadFloat(*flightObj, "launchDelay", profile.flight.launchDelay, 0.0f, 10.0f);
        if (!launchDelay) return std::unexpected(launchDelay.error());
        auto launchPitch = detail::ReadFloat(*flightObj, "launchPitchOffsetDeg", profile.flight.launchPitchOffsetDeg, -85.0f, 85.0f);
        if (!launchPitch) return std::unexpected(launchPitch.error());
        auto maxFlight = detail::ReadFloat(*flightObj, "maxFlightTime", profile.flight.maxFlightTime, 0.1f, 60.0f);
        if (!maxFlight) return std::unexpected(maxFlight.error());
        auto noTargetTimeout = detail::ReadFloat(*flightObj, "noTargetTimeout", profile.flight.noTargetTimeout, 0.0f, 60.0f);
        if (!noTargetTimeout) return std::unexpected(noTargetTimeout.error());
        auto playerFlightMode = detail::ReadPlayerFlightMode(*flightObj);
        if (!playerFlightMode) return std::unexpected(playerFlightMode.error());
        auto searchRadius = detail::ReadFloat(*flightObj, "searchRadius", profile.flight.searchRadius, 50.0f, 20000.0f);
        if (!searchRadius) return std::unexpected(searchRadius.error());
        auto turnRate = detail::ReadFloat(*flightObj, "turnRateDegPerSec", profile.flight.turnRateDegPerSec, 0.0f, 1440.0f);
        if (!turnRate) return std::unexpected(turnRate.error());
        auto accelSpeed = detail::ReadFloat(*flightObj, "accelerateToSpeed", profile.flight.accelerateToSpeed, 0.0f, 10000.0f);
        if (!accelSpeed) return std::unexpected(accelSpeed.error());
        auto meleeDist = detail::ReadFloat(*flightObj, "meleeEngageDistance", profile.flight.meleeEngageDistance, 0.0f, 1500.0f);
        if (!meleeDist) return std::unexpected(meleeDist.error());
        auto meleeTurn = detail::ReadFloat(*flightObj, "meleeTurnMultiplier", profile.flight.meleeTurnMultiplier, 1.0f, 6.0f);
        if (!meleeTurn) return std::unexpected(meleeTurn.error());
        auto meleeMinSpd = detail::ReadFloat(*flightObj, "meleeMinSpeed", profile.flight.meleeMinSpeed, 100.0f, 5000.0f);
        if (!meleeMinSpd) return std::unexpected(meleeMinSpd.error());

        if (const auto tmIt = flightObj->find("targetMode"); tmIt != flightObj->end()) {
          const auto* tmStr = tmIt->second.AsString();
          if (!tmStr) {
            return std::unexpected(ConfigError{ "'targetMode' must be a string" });
          }
          if (*tmStr == "NearestHostile") {
            profile.targetMode = TargetMode::NearestHostile;
          } else if (*tmStr == "Nearest") {
            profile.targetMode = TargetMode::Nearest;
          } else {
            return std::unexpected(ConfigError{ "unknown 'targetMode' value: " + *tmStr });
          }
        }

        profile.flight.gravityScale = *gravity;
        profile.flight.launchDelay = *launchDelay;
        profile.flight.launchPitchOffsetDeg = *launchPitch;
        profile.flight.maxFlightTime = *maxFlight;
        profile.flight.noTargetTimeout = *noTargetTimeout;
        profile.flight.playerFlightMode = *playerFlightMode;
        profile.flight.searchRadius = *searchRadius;
        profile.flight.turnRateDegPerSec = *turnRate;
        profile.flight.accelerateToSpeed = *accelSpeed;
        profile.flight.meleeEngageDistance = *meleeDist;
        profile.flight.meleeTurnMultiplier = *meleeTurn;
        profile.flight.meleeMinSpeed = *meleeMinSpd;
      }

      if (const auto fireIt = entry->find("fireTrail"); fireIt != entry->end()) {
        const auto* fireObj = fireIt->second.AsObject();
        if (!fireObj) {
          return std::unexpected(ConfigError{ "'fireTrail' must be an object" });
        }
        auto enabled = detail::ReadBool(*fireObj, "enabled", false);
        if (!enabled) return std::unexpected(enabled.error());
        auto stepDist = detail::ReadFloat(*fireObj, "stepDistance", profile.fireTrail.stepDistance, 16.0f, 5000.0f);
        if (!stepDist) return std::unexpected(stepDist.error());
        auto maxDrops = detail::ReadUint(*fireObj, "maxDrops", profile.fireTrail.maxDrops, 0u, 1024u);
        if (!maxDrops) return std::unexpected(maxDrops.error());

        profile.fireTrail.enabled = *enabled;
        profile.fireTrail.stepDistance = *stepDist;
        profile.fireTrail.maxDrops = *maxDrops;

        if (const auto spellIt = fireObj->find("spell"); spellIt != fireObj->end()) {
          const auto* spellStr = spellIt->second.AsString();
          if (!spellStr) {
            return std::unexpected(ConfigError{ "'fireTrail.spell' must be a string" });
          }
          auto spellSpec = ParseFormSpec(*spellStr);
          if (!spellSpec) return std::unexpected(spellSpec.error());
          profile.fireTrail.spell = std::move(*spellSpec);
        }
        if (profile.fireTrail.enabled && !profile.fireTrail.spell) {
          return std::unexpected(ConfigError{ "'fireTrail.spell' is required when fireTrail is enabled" });
        }
      }

      if (const auto ghostIt = entry->find("ghostTrail"); ghostIt != entry->end()) {
        const auto* ghostObj = ghostIt->second.AsObject();
        if (!ghostObj) {
          return std::unexpected(ConfigError{ "'ghostTrail' must be an object" });
        }
        auto enabled = detail::ReadBool(*ghostObj, "enabled", false);
        if (!enabled) return std::unexpected(enabled.error());
        auto hideBaseMesh = detail::ReadBool(*ghostObj, "hideBaseMesh", profile.ghostTrail.hideBaseMesh);
        if (!hideBaseMesh) return std::unexpected(hideBaseMesh.error());
        if (const auto modeIt = ghostObj->find("mode"); modeIt != ghostObj->end()) {
          const auto* modeStr = modeIt->second.AsString();
          if (!modeStr) {
            return std::unexpected(ConfigError{ "'ghostTrail.mode' must be a string" });
          }
          if (*modeStr == "Stepped") {
            profile.ghostTrail.mode = Coverage::GhostTrailMode::Stepped;
          } else if (*modeStr == "SmoothPhantom") {
            profile.ghostTrail.mode = Coverage::GhostTrailMode::SmoothPhantom;
          } else {
            return std::unexpected(ConfigError{ "unknown 'ghostTrail.mode' value: " + *modeStr });
          }
        }
        auto interval = detail::ReadFloat(*ghostObj, "interval", profile.ghostTrail.interval, 0.01f, 5.0f);
        if (!interval) return std::unexpected(interval.error());
        auto lifetime = detail::ReadFloat(*ghostObj, "lifetime", profile.ghostTrail.lifetime, 0.05f, 10.0f);
        if (!lifetime) return std::unexpected(lifetime.error());
        auto poolSlots = detail::ReadUint(*ghostObj, "poolSlots", profile.ghostTrail.poolSlots, 1u, 128u);
        if (!poolSlots) return std::unexpected(poolSlots.error());
        auto phantomCount = detail::ReadUint(*ghostObj, "phantomCount", profile.ghostTrail.phantomCount, 1u, 6u);
        if (!phantomCount) return std::unexpected(phantomCount.error());
        auto phantomBaseDelay = detail::ReadFloat(*ghostObj, "phantomBaseDelay", profile.ghostTrail.phantomBaseDelay, 0.01f, 0.50f);
        if (!phantomBaseDelay) return std::unexpected(phantomBaseDelay.error());
        auto phantomDelayStep = detail::ReadFloat(*ghostObj, "phantomDelayStep", profile.ghostTrail.phantomDelayStep, 0.01f, 0.50f);
        if (!phantomDelayStep) return std::unexpected(phantomDelayStep.error());
        auto phantomFadeOut = detail::ReadFloat(*ghostObj, "phantomFadeOut", profile.ghostTrail.phantomFadeOut, 0.02f, 2.0f);
        if (!phantomFadeOut) return std::unexpected(phantomFadeOut.error());
        auto startColor = detail::ReadColor(*ghostObj, "startColor", profile.ghostTrail.gradient.startColor);
        if (!startColor) return std::unexpected(startColor.error());
        auto endColor = detail::ReadColor(*ghostObj, "endColor", profile.ghostTrail.gradient.endColor);
        if (!endColor) return std::unexpected(endColor.error());
        auto startIntensity = detail::ReadFloat(*ghostObj, "startIntensity", profile.ghostTrail.gradient.startIntensity, 0.0f, 50.0f);
        if (!startIntensity) return std::unexpected(startIntensity.error());
        auto endIntensity = detail::ReadFloat(*ghostObj, "endIntensity", profile.ghostTrail.gradient.endIntensity, 0.0f, 50.0f);
        if (!endIntensity) return std::unexpected(endIntensity.error());
        auto rimPower = detail::ReadFloat(*ghostObj, "rimPower", profile.ghostTrail.gradient.rimPower, 0.0f, 20.0f);
        if (!rimPower) return std::unexpected(rimPower.error());

        profile.ghostTrail.enabled = *enabled;
        profile.ghostTrail.hideBaseMesh = *hideBaseMesh;
        profile.ghostTrail.interval = *interval;
        profile.ghostTrail.lifetime = *lifetime;
        profile.ghostTrail.poolSlots = *poolSlots;
        profile.ghostTrail.phantomCount = *phantomCount;
        profile.ghostTrail.phantomBaseDelay = *phantomBaseDelay;
        profile.ghostTrail.phantomDelayStep = *phantomDelayStep;
        profile.ghostTrail.phantomFadeOut = *phantomFadeOut;
        profile.ghostTrail.gradient.startColor = *startColor;
        profile.ghostTrail.gradient.endColor = *endColor;
        profile.ghostTrail.gradient.startIntensity = *startIntensity;
        profile.ghostTrail.gradient.endIntensity = *endIntensity;
        profile.ghostTrail.gradient.rimPower = *rimPower;
      }

      if (const auto wingIt = entry->find("wingAnimation"); wingIt != entry->end()) {
        const auto* wingObj = wingIt->second.AsObject();
        if (!wingObj) {
          return std::unexpected(ConfigError{ "'wingAnimation' must be an object" });
        }
        auto& w = profile.wingAnimation;
        auto enabled = detail::ReadBool(*wingObj, "enabled", false);
        if (!enabled) return std::unexpected(enabled.error());
        auto freq = detail::ReadFloat(*wingObj, "frequencyHz", w.params.frequencyHz, 0.1f, 20.0f);
        if (!freq) return std::unexpected(freq.error());
        auto boost = detail::ReadFloat(*wingObj, "climbFrequencyBoost", w.params.climbFrequencyBoost, 1.0f, 4.0f);
        if (!boost) return std::unexpected(boost.error());
        auto innerAmp = detail::ReadFloat(*wingObj, "innerAmplitudeDeg", w.params.innerAmplitudeDeg, 0.0f, 85.0f);
        if (!innerAmp) return std::unexpected(innerAmp.error());
        auto outerAmp = detail::ReadFloat(*wingObj, "outerAmplitudeDeg", w.params.outerAmplitudeDeg, 0.0f, 85.0f);
        if (!outerAmp) return std::unexpected(outerAmp.error());
        auto outerBias = detail::ReadFloat(*wingObj, "outerBiasDeg", w.params.outerBiasDeg, -45.0f, 45.0f);
        if (!outerBias) return std::unexpected(outerBias.error());
        auto phaseLag = detail::ReadFloat(*wingObj, "outerPhaseLagDeg", w.params.outerPhaseLagDeg, -180.0f, 180.0f);
        if (!phaseLag) return std::unexpected(phaseLag.error());
        auto glidePitch = detail::ReadFloat(*wingObj, "glideDivePitchDeg", w.params.glideDivePitchDeg, 0.0f, 85.0f);
        if (!glidePitch) return std::unexpected(glidePitch.error());
        auto bankMax = detail::ReadFloat(*wingObj, "bankMaxDeg", w.params.bankMaxDeg, 0.0f, 75.0f);
        if (!bankMax) return std::unexpected(bankMax.error());

        auto axis = detail::ReadRotationAxis(*wingObj, "wingAnimation", w.params.axis);
        if (!axis) return std::unexpected(axis.error());

        auto bodyNode = detail::ReadString(*wingObj, "bodyNode", w.bodyNode);
        if (!bodyNode) return std::unexpected(bodyNode.error());
        auto leftInner = detail::ReadString(*wingObj, "leftInnerNode", w.leftInnerNode);
        if (!leftInner) return std::unexpected(leftInner.error());
        auto leftOuter = detail::ReadString(*wingObj, "leftOuterNode", w.leftOuterNode);
        if (!leftOuter) return std::unexpected(leftOuter.error());
        auto rightInner = detail::ReadString(*wingObj, "rightInnerNode", w.rightInnerNode);
        if (!rightInner) return std::unexpected(rightInner.error());
        auto rightOuter = detail::ReadString(*wingObj, "rightOuterNode", w.rightOuterNode);
        if (!rightOuter) return std::unexpected(rightOuter.error());

        w.configured = true;
        w.params.enabled = *enabled;
        w.params.axis = *axis;
        w.params.frequencyHz = *freq;
        w.params.climbFrequencyBoost = *boost;
        w.params.innerAmplitudeDeg = *innerAmp;
        w.params.outerAmplitudeDeg = *outerAmp;
        w.params.outerBiasDeg = *outerBias;
        w.params.outerPhaseLagDeg = *phaseLag;
        w.params.glideDivePitchDeg = *glidePitch;
        w.params.bankMaxDeg = *bankMax;
        w.bodyNode = std::move(*bodyNode);
        w.leftInnerNode = std::move(*leftInner);
        w.leftOuterNode = std::move(*leftOuter);
        w.rightInnerNode = std::move(*rightInner);
        w.rightOuterNode = std::move(*rightOuter);
      }

      if (const auto nodesIt = entry->find("nodeAnimations"); nodesIt != entry->end()) {
        const auto* nodes = nodesIt->second.AsArray();
        if (!nodes) {
          return std::unexpected(ConfigError{ "'nodeAnimations' must be an array" });
        }
        for (const auto& value : *nodes) {
          const auto* nodeObj = value.AsObject();
          if (!nodeObj) {
            return std::unexpected(ConfigError{ "each element of 'nodeAnimations' must be an object" });
          }
          auto name = detail::ReadString(*nodeObj, "node", "");
          if (!name) return std::unexpected(name.error());
          if (detail::Trim(*name).empty() || name->find('\0') != std::string::npos) {
            return std::unexpected(ConfigError{ "'nodeAnimations' requires a non-empty node name" });
          }
          if (std::ranges::any_of(profile.nodeAnimations, [&](const auto& existing) {
            return existing.node.size() == name->size() && detail::EndsWithIgnoreCase(existing.node, *name);
          })) {
            return std::unexpected(ConfigError{ "duplicate node in 'nodeAnimations': " + *name });
          }
          auto axis = detail::ReadRotationAxis(*nodeObj, "nodeAnimations", Flight::RotationAxis::Y);
          if (!axis) return std::unexpected(axis.error());
          auto freq = detail::ReadFloat(*nodeObj, "frequencyHz", 1.0f, 0.1f, 20.0f);
          if (!freq) return std::unexpected(freq.error());
          NodeAnimationConfig animation{ std::move(*name), *axis, *freq, std::nullopt };
          if (nodeObj->contains("amplitudeDeg")) {
            auto amplitude = detail::ReadFloat(*nodeObj, "amplitudeDeg", 0.0f, 0.0f, 180.0f);
            if (!amplitude) return std::unexpected(amplitude.error());
            animation.amplitudeDeg = *amplitude;
          }
          if (const auto samples = nodeObj->find("samplesDeg"); samples != nodeObj->end()) {
            const auto* values = samples->second.AsArray();
            if (animation.amplitudeDeg || !values || values->size() < 2 || values->size() > 256) {
              return std::unexpected(ConfigError{ "samplesDeg requires 2..256 samples and excludes amplitudeDeg" });
            }
            for (const auto& sample : *values) {
              const auto angle = sample.AsNumber();
              if (!angle || !std::isfinite(*angle) || std::abs(*angle) > 360.0) {
                return std::unexpected(ConfigError{ "sample angle must be within -360..360 degrees" });
              }
              animation.samplesDeg.push_back(static_cast<float>(*angle));
            }
          }
          profile.nodeAnimations.push_back(std::move(animation));
        }
      }

      if (const auto avoidIt = entry->find("avoidance"); avoidIt != entry->end()) {
        const auto* avoidObj = avoidIt->second.AsObject();
        if (!avoidObj) {
          return std::unexpected(ConfigError{ "'avoidance' must be an object" });
        }
        auto& a = profile.avoidance;
        auto enabled = detail::ReadBool(*avoidObj, "enabled", a.enabled);
        if (!enabled) return std::unexpected(enabled.error());
        auto probeDist = detail::ReadFloat(*avoidObj, "probeDistance", a.probeDistance, 64.0f, 3000.0f);
        if (!probeDist) return std::unexpected(probeDist.error());
        auto clearance = detail::ReadFloat(*avoidObj, "clearanceRadius", a.clearanceRadius, 8.0f, 500.0f);
        if (!clearance) return std::unexpected(clearance.error());
        auto probeInterval = detail::ReadFloat(*avoidObj, "probeInterval", a.probeInterval, 0.01f, 1.0f);
        if (!probeInterval) return std::unexpected(probeInterval.error());
        auto turnBoost = detail::ReadFloat(*avoidObj, "avoidanceTurnBoost", a.avoidanceTurnBoost, 1.0f, 5.0f);
        if (!turnBoost) return std::unexpected(turnBoost.error());
        auto minGround = detail::ReadFloat(*avoidObj, "minGroundClearance", a.minGroundClearance, 0.0f, 500.0f);
        if (!minGround) return std::unexpected(minGround.error());
        auto diveDist = detail::ReadFloat(*avoidObj, "diveDistance", a.diveDistance, 60.0f, 1500.0f);
        if (!diveDist) return std::unexpected(diveDist.error());
        auto navEnabled = detail::ReadBool(*avoidObj, "navmeshEnabled", a.navmeshEnabled);
        if (!navEnabled) return std::unexpected(navEnabled.error());
        auto navHeight = detail::ReadFloat(*avoidObj, "navmeshFlightHeight", a.navmeshFlightHeight, 24.0f, 600.0f);
        if (!navHeight) return std::unexpected(navHeight.error());
        auto navRepath = detail::ReadFloat(*avoidObj, "navmeshRepathInterval", a.navmeshRepathInterval, 0.05f, 5.0f);
        if (!navRepath) return std::unexpected(navRepath.error());
        auto navMaxNodes = detail::ReadUint(*avoidObj, "navmeshMaxNodes", a.navmeshMaxNodes, 16u, 4096u);
        if (!navMaxNodes) return std::unexpected(navMaxNodes.error());
        auto verticalVault = detail::ReadBool(*avoidObj, "verticalVaultEnabled", a.verticalVaultEnabled);
        if (!verticalVault) return std::unexpected(verticalVault.error());
        auto vaultCeiling = detail::ReadFloat(*avoidObj, "vaultMinCeiling", a.vaultMinCeiling, 64.0f, 800.0f);
        if (!vaultCeiling) return std::unexpected(vaultCeiling.error());
        auto dubinsOvershoot = detail::ReadBool(*avoidObj, "dubinsOvershootEnabled", a.dubinsOvershootEnabled);
        if (!dubinsOvershoot) return std::unexpected(dubinsOvershoot.error());
        auto dubinsMargin = detail::ReadFloat(*avoidObj, "dubinsTurnMargin", a.dubinsTurnMargin, 0.70f, 2.0f);
        if (!dubinsMargin) return std::unexpected(dubinsMargin.error());

        a.enabled = *enabled;
        a.probeDistance = *probeDist;
        a.clearanceRadius = *clearance;
        a.probeInterval = *probeInterval;
        a.avoidanceTurnBoost = *turnBoost;
        a.minGroundClearance = *minGround;
        a.diveDistance = *diveDist;
        a.navmeshEnabled = *navEnabled;
        a.navmeshFlightHeight = *navHeight;
        a.navmeshRepathInterval = *navRepath;
        a.navmeshMaxNodes = *navMaxNodes;
        a.verticalVaultEnabled = *verticalVault;
        a.vaultMinCeiling = *vaultCeiling;
        a.dubinsOvershootEnabled = *dubinsOvershoot;
        a.dubinsTurnMargin = *dubinsMargin;
      }

      profiles.push_back(std::move(profile));
    }

    return profiles;
  }

  inline std::string SerializeProfilesJson(std::span<const ProjectileProfile> profiles)
  {
    const auto formatColor = [](const Coverage::ColorRGBA& c) {
      return "[" + detail::FormatFloat(c.r) + ", " +
             detail::FormatFloat(c.g) + ", " +
             detail::FormatFloat(c.b) + ", " +
             detail::FormatFloat(c.a) + "]";
    };

    std::string out;
    out.reserve(profiles.size() * 1400 + 64);
    out += "{\n  \"schemaVersion\": 1,\n  \"projectiles\": [\n";

    for (std::size_t idx = 0; idx < profiles.size(); ++idx) {
      const auto& p = profiles[idx];
      out += "    {\n";
      out += "      \"projectile\": " + detail::EscapeJsonString(FormatFormSpec(p.projectile)) + ",\n";
      out += "      \"casterFilter\": " + detail::EscapeJsonString(detail::CasterFilterToString(p.casterFilter)) + ",\n";

      out += "      \"flight\": {\n";
      out += "        \"gravityScale\": " + detail::FormatFloat(p.flight.gravityScale) + ",\n";
      out += "        \"launchDelay\": " + detail::FormatFloat(p.flight.launchDelay) + ",\n";
      out += "        \"launchPitchOffsetDeg\": " + detail::FormatFloat(p.flight.launchPitchOffsetDeg) + ",\n";
      out += "        \"maxFlightTime\": " + detail::FormatFloat(p.flight.maxFlightTime) + ",\n";
      out += "        \"noTargetTimeout\": " + detail::FormatFloat(p.flight.noTargetTimeout) + ",\n";
      out += "        \"playerFlightMode\": " + detail::EscapeJsonString(detail::PlayerFlightModeToString(p.flight.playerFlightMode)) + ",\n";
      out += "        \"targetMode\": " + detail::EscapeJsonString(detail::TargetModeToString(p.targetMode)) + ",\n";
      out += "        \"searchRadius\": " + detail::FormatFloat(p.flight.searchRadius) + ",\n";
      out += "        \"turnRateDegPerSec\": " + detail::FormatFloat(p.flight.turnRateDegPerSec) + ",\n";
      out += "        \"accelerateToSpeed\": " + detail::FormatFloat(p.flight.accelerateToSpeed) + ",\n";
      out += "        \"meleeEngageDistance\": " + detail::FormatFloat(p.flight.meleeEngageDistance) + ",\n";
      out += "        \"meleeTurnMultiplier\": " + detail::FormatFloat(p.flight.meleeTurnMultiplier) + ",\n";
      out += "        \"meleeMinSpeed\": " + detail::FormatFloat(p.flight.meleeMinSpeed) + "\n";
      out += "      },\n";

      out += "      \"fireTrail\": {\n";
      out += std::string("        \"enabled\": ") + (p.fireTrail.enabled ? "true" : "false") + ",\n";
      if (p.fireTrail.spell) {
        out += "        \"spell\": " + detail::EscapeJsonString(FormatFormSpec(*p.fireTrail.spell)) + ",\n";
      }
      out += "        \"stepDistance\": " + detail::FormatFloat(p.fireTrail.stepDistance) + ",\n";
      out += "        \"maxDrops\": " + detail::FormatUint(p.fireTrail.maxDrops) + "\n";
      out += "      },\n";

      out += "      \"ghostTrail\": {\n";
      out += std::string("        \"enabled\": ") + (p.ghostTrail.enabled ? "true" : "false") + ",\n";
      out += std::string("        \"hideBaseMesh\": ") + (p.ghostTrail.hideBaseMesh ? "true" : "false") + ",\n";
      out += "        \"mode\": " + detail::EscapeJsonString(detail::GhostTrailModeToString(p.ghostTrail.mode)) + ",\n";
      out += "        \"interval\": " + detail::FormatFloat(p.ghostTrail.interval) + ",\n";
      out += "        \"lifetime\": " + detail::FormatFloat(p.ghostTrail.lifetime) + ",\n";
      out += "        \"poolSlots\": " + detail::FormatUint(p.ghostTrail.poolSlots) + ",\n";
      out += "        \"phantomCount\": " + detail::FormatUint(p.ghostTrail.phantomCount) + ",\n";
      out += "        \"phantomBaseDelay\": " + detail::FormatFloat(p.ghostTrail.phantomBaseDelay) + ",\n";
      out += "        \"phantomDelayStep\": " + detail::FormatFloat(p.ghostTrail.phantomDelayStep) + ",\n";
      out += "        \"phantomFadeOut\": " + detail::FormatFloat(p.ghostTrail.phantomFadeOut) + ",\n";
      out += "        \"startColor\": " + formatColor(p.ghostTrail.gradient.startColor) + ",\n";
      out += "        \"endColor\": " + formatColor(p.ghostTrail.gradient.endColor) + ",\n";
      out += "        \"startIntensity\": " + detail::FormatFloat(p.ghostTrail.gradient.startIntensity) + ",\n";
      out += "        \"endIntensity\": " + detail::FormatFloat(p.ghostTrail.gradient.endIntensity) + ",\n";
      out += "        \"rimPower\": " + detail::FormatFloat(p.ghostTrail.gradient.rimPower) + "\n";
      out += "      },\n";

      if (p.wingAnimation.configured || p.wingAnimation.params.enabled) {
        out += "      \"wingAnimation\": {\n";
        out += std::string("        \"enabled\": ") + (p.wingAnimation.params.enabled ? "true" : "false") + ",\n";
        out += "        \"axis\": " + detail::EscapeJsonString(detail::RotationAxisToString(p.wingAnimation.params.axis)) + ",\n";
        out += "        \"frequencyHz\": " + detail::FormatFloat(p.wingAnimation.params.frequencyHz) + ",\n";
        out += "        \"climbFrequencyBoost\": " + detail::FormatFloat(p.wingAnimation.params.climbFrequencyBoost) + ",\n";
        out += "        \"innerAmplitudeDeg\": " + detail::FormatFloat(p.wingAnimation.params.innerAmplitudeDeg) + ",\n";
        out += "        \"outerAmplitudeDeg\": " + detail::FormatFloat(p.wingAnimation.params.outerAmplitudeDeg) + ",\n";
        out += "        \"outerBiasDeg\": " + detail::FormatFloat(p.wingAnimation.params.outerBiasDeg) + ",\n";
        out += "        \"outerPhaseLagDeg\": " + detail::FormatFloat(p.wingAnimation.params.outerPhaseLagDeg) + ",\n";
        out += "        \"glideDivePitchDeg\": " + detail::FormatFloat(p.wingAnimation.params.glideDivePitchDeg) + ",\n";
        out += "        \"bankMaxDeg\": " + detail::FormatFloat(p.wingAnimation.params.bankMaxDeg) + ",\n";
        out += "        \"bodyNode\": " + detail::EscapeJsonString(p.wingAnimation.bodyNode) + ",\n";
        out += "        \"leftInnerNode\": " + detail::EscapeJsonString(p.wingAnimation.leftInnerNode) + ",\n";
        out += "        \"leftOuterNode\": " + detail::EscapeJsonString(p.wingAnimation.leftOuterNode) + ",\n";
        out += "        \"rightInnerNode\": " + detail::EscapeJsonString(p.wingAnimation.rightInnerNode) + ",\n";
        out += "        \"rightOuterNode\": " + detail::EscapeJsonString(p.wingAnimation.rightOuterNode) + "\n";
        out += "      },\n";
      }

      if (!p.nodeAnimations.empty()) {
        out += "      \"nodeAnimations\": [\n";
        for (std::size_t nodeIndex = 0; nodeIndex < p.nodeAnimations.size(); ++nodeIndex) {
          const auto& animation = p.nodeAnimations[nodeIndex];
          out += "        { \"node\": " + detail::EscapeJsonString(animation.node);
          out += ", \"axis\": " + detail::EscapeJsonString(detail::RotationAxisToString(animation.axis));
          out += ", \"frequencyHz\": " + detail::FormatFloat(animation.frequencyHz);
          if (!animation.samplesDeg.empty()) {
            out += ", \"samplesDeg\": [";
            for (std::size_t i = 0; i < animation.samplesDeg.size(); ++i) {
              if (i > 0) out += ", ";
              out += detail::FormatFloat(animation.samplesDeg[i]);
            }
            out += "]";
          }
          if (animation.amplitudeDeg) {
            out += ", \"amplitudeDeg\": " + detail::FormatFloat(*animation.amplitudeDeg);
          }
          out += nodeIndex + 1 < p.nodeAnimations.size() ? " },\n" : " }\n";
        }
        out += "      ],\n";
      }

      out += "      \"avoidance\": {\n";
      out += std::string("        \"enabled\": ") + (p.avoidance.enabled ? "true" : "false") + ",\n";
      out += "        \"probeDistance\": " + detail::FormatFloat(p.avoidance.probeDistance) + ",\n";
      out += "        \"clearanceRadius\": " + detail::FormatFloat(p.avoidance.clearanceRadius) + ",\n";
      out += "        \"probeInterval\": " + detail::FormatFloat(p.avoidance.probeInterval) + ",\n";
      out += "        \"avoidanceTurnBoost\": " + detail::FormatFloat(p.avoidance.avoidanceTurnBoost) + ",\n";
      out += "        \"minGroundClearance\": " + detail::FormatFloat(p.avoidance.minGroundClearance) + ",\n";
      out += "        \"diveDistance\": " + detail::FormatFloat(p.avoidance.diveDistance) + ",\n";
      out += std::string("        \"navmeshEnabled\": ") + (p.avoidance.navmeshEnabled ? "true" : "false") + ",\n";
      out += "        \"navmeshFlightHeight\": " + detail::FormatFloat(p.avoidance.navmeshFlightHeight) + ",\n";
      out += "        \"navmeshRepathInterval\": " + detail::FormatFloat(p.avoidance.navmeshRepathInterval) + ",\n";
      out += "        \"navmeshMaxNodes\": " + detail::FormatUint(p.avoidance.navmeshMaxNodes) + ",\n";
      out += std::string("        \"verticalVaultEnabled\": ") + (p.avoidance.verticalVaultEnabled ? "true" : "false") + ",\n";
      out += "        \"vaultMinCeiling\": " + detail::FormatFloat(p.avoidance.vaultMinCeiling) + ",\n";
      out += std::string("        \"dubinsOvershootEnabled\": ") + (p.avoidance.dubinsOvershootEnabled ? "true" : "false") + ",\n";
      out += "        \"dubinsTurnMargin\": " + detail::FormatFloat(p.avoidance.dubinsTurnMargin) + "\n";
      out += "      }\n";

      out += idx + 1 < profiles.size() ? "    },\n" : "    }\n";
    }

    out += "  ]\n}\n";
    return out;
  }

  inline std::expected<std::string, ConfigError> UpdateProfileJson(
    std::string_view text, const ProjectileProfile& updated)
  {
    auto profiles = ParseProfilesJson(text);
    if (!profiles) {
      return std::unexpected(profiles.error());
    }

    // The last matching definition is the active one when a file contains duplicates.
    for (auto it = profiles->rbegin(); it != profiles->rend(); ++it) {
      if (it->projectile == updated.projectile) {
        *it = updated;
        return SerializeProfilesJson(*profiles);
      }
    }
    return std::unexpected(ConfigError{ "no profile for " + FormatFormSpec(updated.projectile) });
  }

  inline IniParseResult ParseGlobalIni(std::string_view iniText)
  {
    IniParseResult result{};
    std::size_t pos = 0;
    while (pos < iniText.size()) {
      auto eol = iniText.find('\n', pos);
      if (eol == iniText.npos) {
        eol = iniText.size();
      }
      const std::string_view rawLine = iniText.substr(pos, eol - pos);
      pos = eol < iniText.size() ? eol + 1 : iniText.size();

      const auto commentPos = rawLine.find_first_of(";#");
      const auto text = detail::Trim(rawLine.substr(0, commentPos));
      if (text.empty() || text.front() == '[') {
        continue;
      }

      const auto eq = text.find('=');
      if (eq == text.npos) {
        result.warnings.push_back("INI line lacks '=': " + std::string(text));
        continue;
      }

      const auto key = detail::Trim(text.substr(0, eq));
      const auto value = detail::Trim(text.substr(eq + 1));

      std::uint32_t number{};
      const auto [ptr, ec] = std::from_chars(value.data(), value.data() + value.size(), number);
      if (ec != std::errc{} || ptr != value.data() + value.size()) {
        result.warnings.push_back("INI invalid integer for " + std::string(key) + ": " + std::string(value));
        continue;
      }

      if (key == "MaxActiveBirds" && number >= 1 && number <= Flight::kMaxActiveBirds) {
        result.limits.maxActiveBirds = number;
      } else if (key == "MaxPlayerPatrols" && number >= 1 && number <= Flight::kMaxActiveBirds) {
        result.limits.maxPlayerPatrols = number;
      } else if (key == "SlotsPerProjectile" && number >= 1 && number <= 256) {
        result.limits.slotsPerProjectile = number;
      } else if (key == "TotalSlots" && number >= 1 && number <= 2048) {
        result.limits.totalSlots = number;
      } else if (key == "ClonesPerFrame" && number >= 1 && number <= 32) {
        result.limits.clonesPerFrame = number;
      } else if (key == "CloneBudgetMs" && number >= 1 && number <= 100) {
        result.limits.cloneBudgetMs = static_cast<float>(number);
      } else if (key == "IdlePoolSeconds" && number >= 1 && number <= 3600) {
        result.limits.idlePoolSeconds = static_cast<float>(number);
      } else if (key == "VerboseLog" && number <= 1) {
        result.limits.verboseLog = number == 1;
      } else {
        result.warnings.push_back("INI unknown key or out-of-range value: " + std::string(key) + "=" + std::string(value));
      }
    }
    return result;
  }

  inline std::string SerializeGlobalIni(const GlobalLimits& limits)
  {
    const auto clampUint = [](std::uint32_t v, std::uint32_t lo, std::uint32_t hi) {
      return std::clamp(v, lo, hi);
    };
    const auto clampFloatToUint = [](float v, std::uint32_t lo, std::uint32_t hi) {
      if (!std::isfinite(v)) {
        return lo;
      }
      const long long rounded = static_cast<long long>(std::llround(v));
      if (rounded < static_cast<long long>(lo)) {
        return lo;
      }
      if (rounded > static_cast<long long>(hi)) {
        return hi;
      }
      return static_cast<std::uint32_t>(rounded);
    };

    std::string out;
    out.reserve(256);
    out += "[General]\r\n";
    out += "MaxActiveBirds = " + detail::FormatUint(clampUint(limits.maxActiveBirds, 1u, Flight::kMaxActiveBirds)) + "\r\n";
    out += "MaxPlayerPatrols = " + detail::FormatUint(clampUint(limits.maxPlayerPatrols, 1u, Flight::kMaxActiveBirds)) + "\r\n";
    out += "SlotsPerProjectile = " + detail::FormatUint(clampUint(limits.slotsPerProjectile, 1u, 256u)) + "\r\n";
    out += "TotalSlots = " + detail::FormatUint(clampUint(limits.totalSlots, 1u, 2048u)) + "\r\n";
    out += "ClonesPerFrame = " + detail::FormatUint(clampUint(limits.clonesPerFrame, 1u, 32u)) + "\r\n";
    out += "CloneBudgetMs = " + detail::FormatUint(clampFloatToUint(limits.cloneBudgetMs, 1u, 100u)) + "\r\n";
    out += "IdlePoolSeconds = " + detail::FormatUint(clampFloatToUint(limits.idlePoolSeconds, 1u, 3600u)) + "\r\n";
    out += std::string("VerboseLog = ") + (limits.verboseLog ? "1" : "0") + "\r\n";
    return out;
  }
}
