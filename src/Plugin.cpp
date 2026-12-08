#include "PCH.h"
#include "Firebird/FirebirdAPI.h"

import Firebird.Logger;
import Firebird.Settings;
import Firebird.SettingsMenu;
import Firebird.SilhouettePool;
import Firebird.ProjectileRuntime;
import Firebird.GuardianRuntime;
import Firebird.ProjectileHooks;
import Firebird.ProjectileModes;
import Firebird.SpellEditor;
import Firebird.PluginApi;
import Firebird.PapyrusApi;

namespace
{
  using Firebird::Flight::SessionReset;

  struct PlayerTransitions final :
    RE::BSTEventSink<RE::TESActorLocationChangeEvent>,
    RE::BSTEventSink<RE::TESDeathEvent>
  {
    RE::BSEventNotifyControl ProcessEvent(
      const RE::TESActorLocationChangeEvent* event, RE::BSTEventSource<RE::TESActorLocationChangeEvent>*) override
    {
      if (event && event->actor && event->actor->IsPlayerRef() && event->oldLoc != event->newLoc) {
        resets.Request(SessionReset::LocationChange);
      }
      return RE::BSEventNotifyControl::kContinue;
    }

    RE::BSEventNotifyControl ProcessEvent(
      const RE::TESDeathEvent* event, RE::BSTEventSource<RE::TESDeathEvent>*) override
    {
      if (event && event->dead && event->actorDying && event->actorDying->IsPlayerRef()) {
        resets.Request(SessionReset::PlayerDeath);
      }
      return RE::BSEventNotifyControl::kContinue;
    }

    Firebird::Flight::SessionResetSignal resets{};
  };

  struct PluginState
  {
    Firebird::SettingsStore                      settings{};
    Firebird::SpellEditor                        spellEditor{};
    Firebird::Silhouettes::SilhouettePoolManager silhouettes{};
    Firebird::ProjectileRuntime                  projectiles{ settings };
    Firebird::GuardianRuntime                    guardians{};
    PlayerTransitions                            playerTransitions{};
    double                                       gameTime{ 0.0 };
    bool                                         supportedRuntime{ false };
    bool                                         operational{ false };
    bool                                         enteredWorld{ false };
    bool                                         frameHooksInstalled{ false };
    bool                                         silhouetteHooksInitialized{ false };
    bool                                         silhouetteHooksReady{ false };
  };

  std::unique_ptr<PluginState> plugin;

  bool IsAuditedRuntime() noexcept
  {
    const auto version = REL::Module::get().version();
    return (REL::Module::IsSE() && version == REL::Version{ 1, 5, 97, 0 }) ||
           (REL::Module::IsAE() && version == REL::Version{ 1, 6, 1170, 0 }) ||
           (REL::Module::IsVR() && version == REL::Version{ 1, 4, 15, 0 });
  }

  void ReloadAllState()
  {
    if (!plugin) {
      return;
    }
    plugin->spellEditor.ResetAll();
    plugin->spellEditor.LoadPatchDirectory();
    plugin->settings.ReloadAll();
    plugin->settings.RefreshBirdLimitCache();
    plugin->projectiles.SyncInitialSuppressRules(true);
  }

  void ResetSession(bool playable, std::string_view reason, bool resetSessionEdits)
  {
    if (!plugin) {
      return;
    }
    if (resetSessionEdits) {
      Firebird::PluginApi::AdvanceSessionGeneration();
    }
    plugin->silhouettes.Reset();
    plugin->guardians.Reset();
    plugin->projectiles.Reset();
    Firebird::ProjectileHooks::PublishModes({});
    if (resetSessionEdits) {
      plugin->spellEditor.SetSessionScope(false);
      plugin->spellEditor.ResetSessionEdits();
      plugin->settings.SetSessionScope(false);
      plugin->settings.ResetSessionRegistrations();
      plugin->settings.RefreshSpellCatalog();
      plugin->settings.RefreshBirdLimitCache();
      if (playable && plugin->operational) {
        plugin->spellEditor.SetSessionScope(true);
        plugin->settings.SetSessionScope(true);
        plugin->projectiles.SyncInitialSuppressRules(true);
      } else {
        plugin->projectiles.ClearInitialSuppressRules();
      }
    }
    plugin->gameTime = 0.0;
    plugin->projectiles.SetOperational(playable && plugin->operational);
    if (!playable) {
      plugin->enteredWorld = false;
    }
#ifdef FIREBIRD_DIAGNOSTICS
    logger::debug(
      "Firebird: session reset ({}) playable={} resetSessionEdits={}",
      reason,
      playable,
      resetSessionEdits);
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
        ResetSession(false, "quit/reset", true);
        return;
      }

      auto* ui = RE::UI::GetSingleton();
      const bool inMainMenu = ui && ui->IsMenuOpen(RE::MainMenu::MENU_NAME);
      if (inMainMenu && plugin->enteredWorld) {
        ResetSession(false, "main menu", true);
        return;
      }

      const bool loading = !ui || inMainMenu || ui->IsMenuOpen(RE::LoadingMenu::MENU_NAME);
      if (loading) {
        return;
      }

      const auto reset = plugin->playerTransitions.resets.Consume();
      if (reset != SessionReset::None) {
        ResetSession(true, reset == SessionReset::PlayerDeath ? "player death" : "location change", false);
      }
      if (!plugin->enteredWorld) {
        plugin->spellEditor.SetSessionScope(true);
        plugin->settings.SetSessionScope(true);
        plugin->projectiles.SyncInitialSuppressRules(true);
      }
      plugin->enteredWorld = true;
      plugin->projectiles.SetOperational(true);
      plugin->settings.RefreshBirdLimitCache();

      if (!ui->GameIsPaused()) {
        const float delta = RE::Main::QFrameAnimTime();
        if (delta > 0.0f && std::isfinite(delta)) {
          plugin->gameTime += static_cast<double>(delta);
        }

        plugin->projectiles.UpdateFrame(delta, plugin->gameTime, plugin->silhouettes, plugin->silhouetteHooksReady);
        plugin->guardians.Update(delta, plugin->settings.Guardians(), plugin->projectiles);
      }
    }

    static inline REL::Relocation<decltype(Thunk)> original;
  };

  struct Shutdown
  {
    static void Thunk()
    {
      Firebird::PluginApi::Unbind();
      if (plugin) {
        plugin->operational = false;
        ResetSession(false, "shutdown", true);
        plugin->spellEditor.Shutdown();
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

  void OnExternalMessage(SKSE::MessagingInterface::Message* a_message)
  {
    Firebird::PluginApi::HandleExternalMessage(a_message);
  }

  void OnSKSEMessage(SKSE::MessagingInterface::Message* a_message)
  {
    if (!a_message || !plugin) {
      return;
    }

    switch (a_message->type) {
      case SKSE::MessagingInterface::kInputLoaded:
        if (!plugin->frameHooksInstalled) {
          plugin->frameHooksInstalled = InstallFrameHooks();
          plugin->operational = plugin->supportedRuntime && plugin->frameHooksInstalled;
        }
        break;
      case SKSE::MessagingInterface::kDataLoaded:
        if (plugin->supportedRuntime && !plugin->frameHooksInstalled) {
          plugin->frameHooksInstalled = InstallFrameHooks();
          plugin->operational = plugin->supportedRuntime && plugin->frameHooksInstalled;
        }
        if (!plugin->supportedRuntime || !plugin->operational) {
          logger::error(
            "Firebird: runtime {} is unsupported or frame hooks failed; skipping hooks, patches, and API activation",
            REL::Module::get().version().string());
          break;
        }
        plugin->spellEditor.SetSessionScope(false);
        plugin->settings.SetSessionScope(false);
        plugin->spellEditor.LoadPatchDirectory();
        plugin->settings.LoadJsonProfiles();
        plugin->settings.RefreshBirdLimitCache();
        plugin->projectiles.SyncInitialSuppressRules(true);
        Firebird::PluginApi::MarkReady();
        Firebird::SettingsMenu::Register(plugin->settings);
        Firebird::ProjectileHooks::Install();
        if (auto* events = RE::ScriptEventSourceHolder::GetSingleton()) {
          events->AddEventSink<RE::TESActorLocationChangeEvent>(&plugin->playerTransitions);
          events->AddEventSink<RE::TESDeathEvent>(&plugin->playerTransitions);
        } else {
          logger::warn("Firebird: player transition event source unavailable");
        }
        break;
      case SKSE::MessagingInterface::kPreLoadGame:
        ResetSession(false, "PreLoadGame", true);
        break;
      case SKSE::MessagingInterface::kNewGame:
        ResetSession(true, "NewGame", true);
        break;
      case SKSE::MessagingInterface::kPostLoadGame:
        ResetSession(true, "PostLoadGame", false);
        if (plugin->operational) {
          plugin->spellEditor.SetSessionScope(true);
          plugin->settings.SetSessionScope(true);
          plugin->projectiles.SyncInitialSuppressRules(true);
        }
        break;
      default:
        break;
    }
  }

  void OnRevert(SKSE::SerializationInterface*)
  {
    ResetSession(false, "Revert", true);
  }
}

extern "C" __declspec(dllexport) const FirebirdApiV1* Firebird_GetApiV1(void)
{
  return Firebird::PluginApi::GetTable();
}

SKSEPluginLoad(const SKSE::LoadInterface* a_skse)
{
  if (!Firebird::Logging::SetupLog()) {
    return false;
  }

  logger::info("Firebird 0.2.0 loading");
  SKSE::Init(a_skse, { .log = false, .trampoline = true, .trampolineSize = 256 });

  plugin = std::make_unique<PluginState>();
  plugin->supportedRuntime = IsAuditedRuntime();
  if (!plugin->supportedRuntime) {
    logger::error(
      "Firebird: unaudited Skyrim runtime {}; plugin will remain inactive (no hooks or form patches will be installed)",
      REL::Module::get().version().string());
  }
  plugin->settings.LoadIni();
  Firebird::PluginApi::Bind(plugin->settings, plugin->spellEditor, plugin->projectiles, &ReloadAllState);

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
  if (!messaging->RegisterListener(nullptr, OnExternalMessage)) {
    logger::warn("Firebird: failed to register external plugin API message listener");
  }

  (void)Firebird::PapyrusApi::Register();

  serialization->SetUniqueID(0x46425244);  // FBRD; transient runtime state is never written to saves.
  serialization->SetRevertCallback(OnRevert);

  logger::info("Firebird 0.2.0 initialized; awaiting DataLoaded/InputLoaded");
  return true;
}
