module;

#include <algorithm>
#include <cstdint>
#include <format>
#include <iterator>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

export module Firebird.SpellMenu;

export namespace Firebird::SpellMenu
{
  struct Entry
  {
    std::uint32_t spellFormId{};
    std::uint32_t projectileFormId{};
    std::string label{};
  };

  inline std::string DisplayText(std::string_view text)
  {
    std::string result{ text };
    for (std::size_t offset = 0; offset + 1 < result.size(); ++offset) {
      if (result.compare(offset, 2, "\xD0\x81") == 0) {
        result.replace(offset, 2, "\xD0\x95");  // Ё -> Е
      } else if (result.compare(offset, 2, "\xD1\x91") == 0) {
        result.replace(offset, 2, "\xD0\xB5");  // ё -> е
      }
    }
    return result;
  }

  // The engine adapter supplies one entry for each effect that points to an active profile.
  inline void Finalize(std::vector<Entry>& entries)
  {
    const auto forms = [](const Entry& entry) {
      return std::pair{ entry.spellFormId, entry.projectileFormId };
    };
    std::ranges::sort(entries, {}, forms);
    const auto duplicates = std::ranges::unique(entries, {}, forms);
    entries.erase(duplicates.begin(), duplicates.end());

    for (auto& entry : entries) {
      entry.label = entry.label.empty() ? std::format("{:08X}", entry.spellFormId) : DisplayText(entry.label);
    }
    const auto byLabel = [](const Entry& a, const Entry& b) {
      return std::tie(a.label, a.spellFormId, a.projectileFormId) <
             std::tie(b.label, b.spellFormId, b.projectileFormId);
    };
    std::ranges::sort(entries, byLabel);
    for (auto first = entries.begin(); first != entries.end();) {
      const auto last = std::find_if(std::next(first), entries.end(), [&](const Entry& entry) {
        return entry.label != first->label;
      });
      if (std::next(first) != last) {
        for (auto it = first; it != last; ++it) {
          it->label += std::format(" [{:08X}/{:08X}]", it->spellFormId, it->projectileFormId);
        }
      }
      first = last;
    }
  }
}
