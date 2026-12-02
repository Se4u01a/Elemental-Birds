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
#include <string>
#include <string_view>
#include <variant>
#include <vector>

export module Firebird.Config;
import Firebird.FlightMath;
import Firebird.Coverage;
import Firebird.Navigation;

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
    std::uint32_t           maxDrops{ 24 };
  };

  struct GhostTrailConfig
  {
    bool                      enabled{ false };
    float                     interval{ 0.07f };
    float                     lifetime{ 0.45f };
    std::uint32_t             poolSlots{ 16 };
    Coverage::CoolingGradient gradient{};
  };

  struct WingAnimationConfig
  {
    Flight::WingFlapParams params{};
    std::string            bodyNode{ "BirdOPreyBody01" };
    std::string            leftInnerNode{ "bopWingL05" };
    std::string            leftOuterNode{ "bopWingL06" };
    std::string            rightInnerNode{ "bopWingR05" };
    std::string            rightOuterNode{ "bopWingR06" };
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
  };

  struct GlobalLimits
  {
    std::uint32_t maxActiveBirds{ 16 };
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
  }  // namespace detail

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
        auto searchRadius = detail::ReadFloat(*flightObj, "searchRadius", profile.flight.searchRadius, 50.0f, 20000.0f);
        if (!searchRadius) return std::unexpected(searchRadius.error());
        auto turnRate = detail::ReadFloat(*flightObj, "turnRateDegPerSec", profile.flight.turnRateDegPerSec, 0.0f, 1440.0f);
        if (!turnRate) return std::unexpected(turnRate.error());
        auto accelSpeed = detail::ReadFloat(*flightObj, "accelerateToSpeed", profile.flight.accelerateToSpeed, 0.0f, 10000.0f);
        if (!accelSpeed) return std::unexpected(accelSpeed.error());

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
        profile.flight.searchRadius = *searchRadius;
        profile.flight.turnRateDegPerSec = *turnRate;
        profile.flight.accelerateToSpeed = *accelSpeed;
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
        auto maxDrops = detail::ReadUint(*fireObj, "maxDrops", profile.fireTrail.maxDrops, 1u, 256u);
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
        auto interval = detail::ReadFloat(*ghostObj, "interval", profile.ghostTrail.interval, 0.01f, 5.0f);
        if (!interval) return std::unexpected(interval.error());
        auto lifetime = detail::ReadFloat(*ghostObj, "lifetime", profile.ghostTrail.lifetime, 0.05f, 10.0f);
        if (!lifetime) return std::unexpected(lifetime.error());
        auto poolSlots = detail::ReadUint(*ghostObj, "poolSlots", profile.ghostTrail.poolSlots, 1u, 128u);
        if (!poolSlots) return std::unexpected(poolSlots.error());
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
        profile.ghostTrail.interval = *interval;
        profile.ghostTrail.lifetime = *lifetime;
        profile.ghostTrail.poolSlots = *poolSlots;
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

        if (const auto axisIt = wingObj->find("axis"); axisIt != wingObj->end()) {
          const auto* axisStr = axisIt->second.AsString();
          if (!axisStr) {
            return std::unexpected(ConfigError{ "'wingAnimation.axis' must be a string" });
          }
          if (*axisStr == "X" || *axisStr == "x") {
            w.params.axis = Flight::RotationAxis::X;
          } else if (*axisStr == "Y" || *axisStr == "y") {
            w.params.axis = Flight::RotationAxis::Y;
          } else if (*axisStr == "Z" || *axisStr == "z") {
            w.params.axis = Flight::RotationAxis::Z;
          } else {
            return std::unexpected(ConfigError{ "unknown 'wingAnimation.axis' value: " + *axisStr });
          }
        }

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

        w.params.enabled = *enabled;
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
        auto navEnabled = detail::ReadBool(*avoidObj, "navmeshEnabled", a.navmeshEnabled);
        if (!navEnabled) return std::unexpected(navEnabled.error());
        auto navHeight = detail::ReadFloat(*avoidObj, "navmeshFlightHeight", a.navmeshFlightHeight, 24.0f, 600.0f);
        if (!navHeight) return std::unexpected(navHeight.error());
        auto navRepath = detail::ReadFloat(*avoidObj, "navmeshRepathInterval", a.navmeshRepathInterval, 0.05f, 5.0f);
        if (!navRepath) return std::unexpected(navRepath.error());
        auto navMaxNodes = detail::ReadUint(*avoidObj, "navmeshMaxNodes", a.navmeshMaxNodes, 16u, 4096u);
        if (!navMaxNodes) return std::unexpected(navMaxNodes.error());

        a.enabled = *enabled;
        a.probeDistance = *probeDist;
        a.clearanceRadius = *clearance;
        a.probeInterval = *probeInterval;
        a.avoidanceTurnBoost = *turnBoost;
        a.navmeshEnabled = *navEnabled;
        a.navmeshFlightHeight = *navHeight;
        a.navmeshRepathInterval = *navRepath;
        a.navmeshMaxNodes = *navMaxNodes;
      }

      profiles.push_back(std::move(profile));
    }

    return profiles;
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

      if (key == "MaxActiveBirds" && number >= 1 && number <= 256) {
        result.limits.maxActiveBirds = number;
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
}
