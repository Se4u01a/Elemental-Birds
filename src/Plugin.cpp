#include "PCH.h"

import Firebird.Logger;

namespace
{
  void OnSKSEMessage(SKSE::MessagingInterface::Message* a_message)
  {
    if (!a_message) {
      return;
    }

    switch (a_message->type) {
      case SKSE::MessagingInterface::kDataLoaded:
        logger::info("Firebird: DataLoaded received");
        break;
      case SKSE::MessagingInterface::kPreLoadGame:
      case SKSE::MessagingInterface::kNewGame:
      case SKSE::MessagingInterface::kPostLoadGame:
        logger::debug("Firebird: lifecycle message {}", a_message->type);
        break;
      default:
        break;
    }
  }

  void OnRevert(SKSE::SerializationInterface*)
  {
    logger::debug("Firebird: serialization revert");
  }
}

SKSEPluginLoad(const SKSE::LoadInterface* a_skse)
{
  if (!Firebird::Logging::SetupLog()) {
    return false;
  }

  logger::info("Firebird 0.1.0 loading");
  SKSE::Init(a_skse, { .log = false });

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

  logger::info("Firebird 0.1.0 initialized");
  return true;
}
