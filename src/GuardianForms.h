#pragma once

#include <array>
#include <cstdint>
#include <string_view>

namespace Firebird::GuardianForms
{
  struct SpellBinding
  {
    std::uint32_t enhancement;
    std::uint32_t effect;
    std::uint32_t attack;
    std::uint32_t projectile;
  };

  inline constexpr std::string_view kPlugin = "FirebirdSpell.esp";
  inline constexpr std::uint32_t kBirdLimit = 0x8A0;
  inline constexpr std::array kSpells{
    SpellBinding{ 0x8A1, 0x8A2, 0x803, 0x8A7 },
    SpellBinding{ 0x8A3, 0x8A4, 0x863, 0x8A8 },
    SpellBinding{ 0x8A5, 0x8A6, 0x873, 0x8A9 }
  };
}
