#include "PCH.h"

import Firebird.Logger;
import Firebird.Settings;
import Firebird.SettingsMenu;
import Firebird.SilhouettePool;
import Firebird.ProjectileRuntime;
import Firebird.ProjectileHooks;
import Firebird.ProjectileModes;

namespace
{
  struct PluginState
  {
    Firebird::SettingsStore                      settings{};
    Firebird::Silhouettes::SilhouettePoolManager silhouettes{};
    Firebird::ProjectileRuntime                  projectiles{ settings };
    double                                       gameTime{ 0.0 };
    bool                                         operational{ false };
    std::optional<RE::FormID>                    location;
    bool                                         playerDead{ false };
    bool                                         enteredWorld{ false };
    bool                                         frameHooksInstalled{ false };
    bool                                         silhouetteHooksInitialized{ false };
    bool                                         silhouetteHooksReady{ false };
    std::array<Firebird::Flight::ProjectileMode, Firebird::Flight::kMaxActiveBirds> projectileModes{};
  };

  std::unique_ptr<PluginState> plugin;

  bool IsAuditedRuntime() noexcept
  {
    const auto version = REL::Module::get().version();
    return (REL::Module::IsSE() && version == REL::Version{ 1, 5, 97, 0 }) ||
           (REL::Module::IsAE() && version == REL::Version{ 1, 6, 1170, 0 }) ||
           (REL::Module::IsVR() && version == REL::Version{ 1, 4, 15, 0 });
  }

  void ResetSession(bool playable, std::string_view reason)
  {
    if (!plugin) {
      return;
    }
    plugin->silhouettes.Reset();
    plugin->projectiles.Reset();
    Firebird::ProjectileHooks::PublishModes({});
    plugin->gameTime = 0.0;
    plugin->location.reset();
    plugin->playerDead = false;
    plugin->projectiles.SetOperational(playable && plugin->operational);
    if (!playable) {
      plugin->enteredWorld = false;
    }
#ifdef FIREBIRD_DIAGNOSTICS
    logger::debug("Firebird: session reset ({}) playable={}", reason, playable);
#else
    (void)reason;
#endif
  }

  struct FrameUpdate
  {
    static void Thunk(void* a_platform)
    {
      original(a_platform);

      if (!plugin || !plugin->operational) {
        return;
      }

      auto* main = RE::Main::GetSingleton();
      if (!main) {
        return;
      }

      if (!plugin->silhouetteHooksInitialized) {
        plugin->silhouetteHooksReady = Firebird::Silhouettes::Install();
        plugin->silhouetteHooksInitialized = true;
      }

      const auto& mainState = main->GetRuntimeData();
      if (mainState.quitGame || mainState.resetGame) {
        ResetSession(false, "quit/reset");
        return;
      }

      auto* ui = RE::UI::GetSingleton();
      const bool inMainMenu = ui && ui->IsMenuOpen(RE::MainMenu::MENU_NAME);
      if (inMainMenu && plugin->enteredWorld) {
        ResetSession(false, "main menu");
        return;
      }

      const bool loading = !ui || inMainMenu || ui->IsMenuOpen(RE::LoadingMenu::MENU_NAME);
      if (loading) {
        return;
      }

      auto* player = RE::PlayerCharacter::GetSingleton();
      if (!player) return;
      if (player->IsDead()) {
        if (!plugin->playerDead) {
          ResetSession(false, "player death");
          plugin->playerDead = true;
        }
        return;
      }
      plugin->playerDead = false;
      auto* location = player->GetCurrentLocation();
      const RE::FormID locationId = location ? location->GetFormID() : 0;
      if (plugin->location && *plugin->location != locationId) {
        ResetSession(true, "location change");
      }
      plugin->location = locationId;
      plugin->enteredWorld = true;
      plugin->projectiles.SetOperational(true);

      if (!ui->GameIsPaused()) {
        const float delta = RE::Main::QFrameAnimTime();
        if (delta > 0.0f && std::isfinite(delta)) {
          plugin->gameTime += static_cast<double>(delta);
        }

        plugin->projectiles.UpdateFrame(delta, plugin->gameTime, plugin->silhouettes, plugin->silhouetteHooksReady);
        Firebird::ProjectileHooks::PublishModes(plugin->projectiles.CollectProjectileModes(plugin->projectileModes));
      }
    }

    static inline REL::Relocation<decltype(Thunk)> original;
  };

  struct Shutdown
  {
    static void Thunk()
    {
      if (plugin) {
        plugin->operational = false;
        ResetSession(false, "shutdown");
        Firebird::SettingsMenu::Unbind();
      }
      logger::info("Firebird: transient resources released before engine shutdown");
      original();
    }

    static inline REL::Relocation<decltype(Thunk)> original;
  };

  bool InstallFrameHooks()
  {
    if (!IsAuditedRuntime()) {
      logger::error(
        "Firebird: unaudited runtime {}; frame/shutdown patches skipped",
        REL::Module::get().version().string());
      return false;
    }

    const REL::Relocation<std::uintptr_t> update{ REL::VariantID{ 35565, 36564, 0x5BAB10 } };
    const auto callSite = update.address() + REL::Relocate(0x56D, 0x9DC, 0x611);
    const REL::Relocation<std::uintptr_t> winMain{ REL::VariantID{ 35545, 36544, 0x5B4290 } };
    const auto shutdownSite = winMain.address() + REL::Relocate(0x35, 0x1AE, 0x35);

    if (*reinterpret_cast<const std::uint8_t*>(callSite) != 0xE8 ||
        *reinterpret_cast<const std::uint8_t*>(shutdownSite) != 0xE8) {
      logger::error(
        "Firebird: unexpected call opcode at FrameUpdate/Shutdown ({:X}/{:X}); plugin disabled",
        callSite,
        shutdownSite);
      return false;
    }

    auto& trampoline = SKSE::GetTrampoline();
    FrameUpdate::original = trampoline.write_call<5>(callSite, FrameUpdate::Thunk);
    Shutdown::original = trampoline.write_call<5>(shutdownSite, Shutdown::Thunk);
    logger::info(
      "Firebird: FrameUpdate and Shutdown hooks installed for runtime {}",
      REL::Module::get().version().string());
    return true;
  }

  void OnSKSEMessage(SKSE::MessagingInterface::Message* a_message)
  {
    if (!a_message || !plugin) {
      return;
    }

    switch (a_message->type) {
      case SKSE::MessagingInterface::kDataLoaded:
        plugin->settings.LoadJsonProfiles();
        Firebird::SettingsMenu::Register(plugin->settings);
        Firebird::ProjectileHooks::Install();
        break;
      case SKSE::MessagingInterface::kInputLoaded:
        if (!plugin->frameHooksInstalled) {
          plugin->frameHooksInstalled = InstallFrameHooks();
          plugin->operational = plugin->frameHooksInstalled;
        }
        break;
      case SKSE::MessagingInterface::kPreLoadGame:
        ResetSession(false, "PreLoadGame");
        break;
      case SKSE::MessagingInterface::kNewGame:
        ResetSession(true, "NewGame");
        break;
      case SKSE::MessagingInterface::kPostLoadGame:
        ResetSession(true, "PostLoadGame");
        break;
      default:
        break;
    }
  }

  void OnRevert(SKSE::SerializationInterface*)
  {
    ResetSession(false, "Revert");
  }
}

SKSEPluginLoad(const SKSE::LoadInterface* a_skse)
{
  if (!Firebird::Logging::SetupLog()) {
    return false;
  }

  logger::info("Firebird 0.1.0 loading");
  SKSE::Init(a_skse, { .log = false, .trampoline = true, .trampolineSize = 256 });

  plugin = std::make_unique<PluginState>();
  plugin->settings.LoadIni();

  const auto* messaging = SKSE::GetMessagingInterface();
  const auto* serialization = SKSE::GetSerializationInterface();
  if (!messaging || !serialization) {
    logger::error("Firebird: required SKSE messaging/serialization interfaces unavailable");
    return false;
  }

  if (!messaging->RegisterListener(OnSKSEMessage)) {
    logger::error("Firebird: failed to register SKSE message listener");
    return false;
  }

  serialization->SetUniqueID(0x46425244);  // FBRD; transient runtime state is never written to saves.
  serialization->SetRevertCallback(OnRevert);

  logger::info("Firebird 0.1.0 initialized; awaiting DataLoaded/InputLoaded");
  return true;
}
