#include "Firebird/FirebirdAPI.h"
#include "Firebird/FirebirdBuilder.hpp"

#include <clocale>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

extern "C" int FirebirdCheckC11Abi(void);

namespace
{
  int failures = 0;

  void Check(bool condition, const char* label)
  {
    if (!condition) {
      std::fprintf(stderr, "[FAIL] %s\n", label);
      ++failures;
    }
  }

  bool Near(float a, float b, float eps = 1.0e-3f)
  {
    return std::fabs(a - b) <= eps;
  }

  struct MockApiState
  {
    std::uint32_t             lastProjId{};
    std::string               lastProfileJson{};
    std::string               lastPatchJson{};
    std::string               lastSpellPatchDocJson{};
    std::uint32_t             applyPatchJsonCalls{};
    FirebirdGuardianDesc      lastGuardian{};
    FirebirdSpellEdit         lastSpellEdit{};
    std::vector<std::string>  effectCalls{};
    FirebirdLaunchRequest     lastLaunch{};
    FirebirdResult            nextResult{ FirebirdResult_Ok };
    std::uint32_t             returnedHandle{ 0x10042u };
  };

  MockApiState g_mock{};

  FirebirdResult MockRegisterProfileJson(
    std::uint32_t projId, const char* json, char* errBuf, std::size_t errBufSize)
  {
    g_mock.lastProjId = projId;
    g_mock.lastProfileJson = json ? json : "";
    if (g_mock.nextResult != FirebirdResult_Ok && errBuf && errBufSize > 0) {
      std::snprintf(errBuf, errBufSize, "mock error");
    }
    return g_mock.nextResult;
  }

  FirebirdResult MockPatchProfileJson(
    std::uint32_t projId, const char* json, char* errBuf, std::size_t errBufSize)
  {
    g_mock.lastProjId = projId;
    g_mock.lastPatchJson = json ? json : "";
    if (g_mock.nextResult != FirebirdResult_Ok && errBuf && errBufSize > 0) {
      std::snprintf(errBuf, errBufSize, "mock patch error");
    }
    return g_mock.nextResult;
  }

  FirebirdResult MockApplyPatchJson(const char* json, char* errBuf, std::size_t errBufSize)
  {
    ++g_mock.applyPatchJsonCalls;
    g_mock.lastSpellPatchDocJson = json ? json : "";
    if (g_mock.nextResult != FirebirdResult_Ok && errBuf && errBufSize > 0) {
      std::snprintf(errBuf, errBufSize, "mock atomic patch error");
    }
    return g_mock.nextResult;
  }

  FirebirdResult MockRegisterGuardian(const FirebirdGuardianDesc* desc)
  {
    g_mock.lastGuardian = *desc;
    return g_mock.nextResult;
  }

  FirebirdResult MockEditSpell(const FirebirdSpellEdit* edit)
  {
    g_mock.lastSpellEdit = *edit;
    return g_mock.nextResult;
  }

  FirebirdResult MockSetSpellEffect(
    std::uint32_t spellId, std::uint32_t idx, const FirebirdEffectValues* vals)
  {
    char buf[128]{};
    std::snprintf(buf, sizeof(buf), "set:%X[%u]:flags=%u:mag=%.1f:area=%u:dur=%u",
      spellId, idx, vals->flags, vals->magnitude, vals->area, vals->duration);
    g_mock.effectCalls.emplace_back(buf);
    return g_mock.nextResult;
  }

  FirebirdResult MockAddSpellEffect(
    std::uint32_t spellId, std::uint32_t mgefId, const FirebirdEffectValues* vals, std::uint32_t* outIndex)
  {
    char buf[128]{};
    std::snprintf(buf, sizeof(buf), "add:%X+%X:mag=%.1f:dur=%u",
      spellId, mgefId, vals->magnitude, vals->duration);
    g_mock.effectCalls.emplace_back(buf);
    if (outIndex) {
      *outIndex = 2u;
    }
    return g_mock.nextResult;
  }

  FirebirdResult MockRemoveSpellEffect(std::uint32_t spellId, std::uint32_t idx)
  {
    char buf[64]{};
    std::snprintf(buf, sizeof(buf), "rem:%X[%u]", spellId, idx);
    g_mock.effectCalls.emplace_back(buf);
    return g_mock.nextResult;
  }

  FirebirdResult MockLaunchGuidedSpell(const FirebirdLaunchRequest* req, std::uint32_t* outHandle)
  {
    g_mock.lastLaunch = *req;
    if (outHandle) {
      *outHandle = g_mock.returnedHandle;
    }
    return g_mock.nextResult;
  }

  FirebirdApiV1 MakeMockApi()
  {
    FirebirdApiV1 api{};
    api.structSize = sizeof(FirebirdApiV1);
    api.apiVersion = FIREBIRD_API_VERSION;
    api.pluginVersion = "0.2.0";
    api.RegisterProfileJson = &MockRegisterProfileJson;
    api.PatchProfileJson = &MockPatchProfileJson;
    api.RegisterGuardian = &MockRegisterGuardian;
    api.EditSpell = &MockEditSpell;
    api.SetSpellEffect = &MockSetSpellEffect;
    api.AddSpellEffect = &MockAddSpellEffect;
    api.RemoveSpellEffect = &MockRemoveSpellEffect;
    api.LaunchGuidedSpell = &MockLaunchGuidedSpell;
    return api;
  }

  struct MockMessaging
  {
    const FirebirdApiV1* servedApi{};
    bool                 acceptDispatch{ true };

    bool Dispatch(std::uint32_t msgType, void* data, std::uint32_t dataLen, const char* receiver) const
    {
      if (!acceptDispatch || msgType != FIREBIRD_MSG_REQUEST_API || !receiver ||
          std::strcmp(receiver, FIREBIRD_PLUGIN_NAME) != 0 ||
          !data || dataLen < sizeof(FirebirdApiRequest)) {
        return false;
      }
      auto* req = static_cast<FirebirdApiRequest*>(data);
      if (req->structSize >= sizeof(FirebirdApiRequest) && req->requestedVersion == FIREBIRD_API_VERSION) {
        req->api = servedApi;
      }
      return true;
    }
  };

  void TestAbiConstants()
  {
    Check(FIREBIRD_API_VERSION == 1u, "FIREBIRD_API_VERSION is 1");
    Check(FIREBIRD_MSG_REQUEST_API == 0x46424150u, "FIREBIRD_MSG_REQUEST_API matches 'FBAP'");
    Check(std::strcmp(FIREBIRD_PLUGIN_NAME, "Firebird") == 0, "FIREBIRD_PLUGIN_NAME is Firebird");
    Check(std::strcmp(FIREBIRD_EXPORT_GET_API, "Firebird_GetApiV1") == 0, "FIREBIRD_EXPORT_GET_API matches");
    Check(sizeof(FirebirdApiV1) > 0 && sizeof(FirebirdApiRequest) > 0, "API structs have valid sizes");
    Check(FirebirdCheckC11Abi() == 1, "C11 ABI layout and offset assertions compile and pass");
  }

  void TestProfileBuilder()
  {
    g_mock = {};
    const auto api = MakeMockApi();

    Firebird::SDK::ProfileBuilder builder;
    builder
      .CasterFilter("Player")
      .TargetMode("NearestHostile")
      .TurnRate(180.0f)
      .Speed(750.0f)
      .SearchRadius(2400.0f)
      .PlayerFlightMode(FirebirdPlayerFlightMode_Patrol)
      .PatrolOrbitRadius(620.0f)
      .GuardianOrbitRadius(320.0f)
      .PatrolOutdoorHeight(410.0f)
      .PatrolIndoorHeight(125.0f)
      .PatrolReturnDistance(1550.0f)
      .IgnoreCollisionUntilImpact(true, 115.0f)
      .Avoidance(true, true, false)
      .GroundSkim(90.0f, 220.0f)
      .FireTrail("FirebirdSpell.esp|0x810", 140.0f, 0)
      .GhostTrail(true, "SmoothPhantom", 3, false)
      .GhostColors({ 1.0f, 0.5f, 0.1f, 0.9f }, { 0.4f, 0.1f, 0.0f, 0.0f }, 3.8f, 0.6f, 2.0f)
      .AddNodeRotation("RingNode", "Z", 3.0f)
      .Swarm(5u, 75.0f, 32.0f, 28.0f, 0.22f, 105.0f, 1.45f)
      .Perch(true, 5u, 1.0f, "FirebirdSpell.esp|0x8B4", "FirebirdSpell.esp|0x801", 64.0f, 320.0f);

    const auto res = builder.Register(&api, 0x05000800u);
    Check(res.Ok(), "ProfileBuilder::Register succeeds with mock API");
    Check(g_mock.lastProjId == 0x05000800u, "ProfileBuilder forwards projFormId");
    Check(g_mock.lastProfileJson.find("\"turnRateDegPerSec\": 180.0") != std::string::npos,
      "ProfileBuilder serializes turnRateDegPerSec");
    Check(g_mock.lastProfileJson.find("\"playerFlightMode\": \"Patrol\"") != std::string::npos,
      "ProfileBuilder serializes playerFlightMode");
    Check(g_mock.lastProfileJson.find("\"patrolOrbitRadius\": 620.0") != std::string::npos &&
            g_mock.lastProfileJson.find("\"guardianOrbitRadius\": 320.0") != std::string::npos &&
            g_mock.lastProfileJson.find("\"patrolOutdoorHeight\": 410.0") != std::string::npos &&
            g_mock.lastProfileJson.find("\"patrolIndoorHeight\": 125.0") != std::string::npos &&
            g_mock.lastProfileJson.find("\"patrolReturnDistance\": 1550.0") != std::string::npos &&
            g_mock.lastProfileJson.find("\"ignoreCollisionUntilImpact\": true") != std::string::npos &&
            g_mock.lastProfileJson.find("\"collisionEnableDistance\": 115.0") != std::string::npos &&
            g_mock.lastProfileJson.find("\"havokEnabled\": false") != std::string::npos,
      "ProfileBuilder serializes orbit radius/height, collision suppression, and havokEnabled");
    Check(g_mock.lastProfileJson.find("\"nodeAnimations\"") != std::string::npos,
      "ProfileBuilder serializes nodeAnimations");
    Check(g_mock.lastProfileJson.find("\"swarm\"") != std::string::npos &&
            g_mock.lastProfileJson.find("\"count\": 5") != std::string::npos &&
            g_mock.lastProfileJson.find("\"flutterAmplitude\": 105.0") != std::string::npos &&
            g_mock.lastProfileJson.find("\"flutterFrequencyHz\": 1.45") != std::string::npos &&
            g_mock.lastProfileJson.find("\"perch\"") != std::string::npos &&
            g_mock.lastProfileJson.find("\"detonateCount\": 5") != std::string::npos &&
            g_mock.lastProfileJson.find("\"detonateSpell\": \"FirebirdSpell.esp|0x8B4\"") != std::string::npos,
      "ProfileBuilder serializes swarm, chaotic flutter, and perch detonation settings");

    Firebird::SDK::ProfileBuilder patchBuilder;
    patchBuilder.TurnRate(220.0f);
    const auto patchRes = patchBuilder.Patch(&api, 0x05000800u);
    Check(patchRes.Ok(), "ProfileBuilder::Patch succeeds with mock API");
    Check(g_mock.lastPatchJson.find("\"turnRateDegPerSec\": 220.0") != std::string::npos,
      "ProfileBuilder::Patch sends partial JSON");

    g_mock.nextResult = FirebirdResult_ValidationFailed;
    const auto errRes = patchBuilder.Patch(&api, 0x05000800u);
    Check(!errRes.Ok() && errRes.code == FirebirdResult_ValidationFailed && errRes.error == "mock patch error",
      "ProfileBuilder propagates error code and message");
    Check(!patchBuilder.Register(nullptr, 0x05000800u).Ok(), "ProfileBuilder rejects null API");
  }

  void TestSpellEditorBuilder()
  {
    // Legacy sequential fallback when ApplyPatchJson is null
    g_mock = {};
    const auto legacyApi = MakeMockApi();

    const auto res = Firebird::SDK::SpellEditorBuilder(0x0001C789u)
      .Cost(42)
      .ChargeTime(0.25f)
      .IgnoreResistance(true)
      .ModifyEffect(0, 85.0f, 20u, std::nullopt)
      .AddEffect(0x000153D3u, 0.5f, 0u, 3u)
      .RemoveEffect(2)
      .Apply(&legacyApi);

    Check(res == FirebirdResult_Ok, "SpellEditorBuilder::Apply succeeds via legacy fallback");
    Check(g_mock.lastSpellEdit.spellFormId == 0x0001C789u, "SpellEditorBuilder forwards spellFormId");
    Check((g_mock.lastSpellEdit.flags & FirebirdSpellEdit_CostOverride) != 0 && g_mock.lastSpellEdit.costOverride == 42,
      "SpellEditorBuilder sets CostOverride");
    Check((g_mock.lastSpellEdit.flags & FirebirdSpellEdit_ChargeTime) != 0 && Near(g_mock.lastSpellEdit.chargeTime, 0.25f),
      "SpellEditorBuilder sets ChargeTime");
    Check((g_mock.lastSpellEdit.flags & FirebirdSpellEdit_IgnoreResistance) != 0 && g_mock.lastSpellEdit.ignoreResistance == 1u,
      "SpellEditorBuilder sets IgnoreResistance");
    Check(g_mock.effectCalls.size() == 3, "SpellEditorBuilder executes all 3 effect operations in order");
    if (g_mock.effectCalls.size() == 3) {
      Check(g_mock.effectCalls[0].find("set:1C789[0]") == 0, "effect op 0 is SetSpellEffect");
      Check(g_mock.effectCalls[1].find("add:1C789+153D3") == 0, "effect op 1 is AddSpellEffect");
      Check(g_mock.effectCalls[2] == "rem:1C789[2]", "effect op 2 is RemoveSpellEffect");
    }
    Check(Firebird::SDK::SpellEditorBuilder(0x1u).Apply(nullptr) == FirebirdResult_NotReady,
      "SpellEditorBuilder rejects null API");

    // Atomic path via ApplyPatchJson when available
    g_mock = {};
    auto atomicApi = MakeMockApi();
    atomicApi.ApplyPatchJson = &MockApplyPatchJson;

    const auto atomicRes = Firebird::SDK::SpellEditorBuilder(0x0001C789u)
      .Cost(42)
      .ChargeTime(0.25f)
      .IgnoreResistance(true)
      .ModifyEffect(0, 85.0f, 20u, std::nullopt)
      .AddEffect(0x000153D3u, 0.5f, 0u, 3u)
      .RemoveEffect(2)
      .Apply(&atomicApi);

    Check(atomicRes == FirebirdResult_Ok, "SpellEditorBuilder::Apply succeeds atomically via ApplyPatchJson");
    Check(g_mock.applyPatchJsonCalls == 1u && g_mock.effectCalls.empty(),
      "SpellEditorBuilder sends one atomic ApplyPatchJson document instead of partial calls");
    Check(g_mock.lastSpellPatchDocJson.find("\"target\": 116617") != std::string::npos &&
            g_mock.lastSpellPatchDocJson.find("\"costOverride\": 42") != std::string::npos &&
            g_mock.lastSpellPatchDocJson.find("\"chargeTime\": 0.25") != std::string::npos &&
            g_mock.lastSpellPatchDocJson.find("\"op\": \"modify\"") != std::string::npos &&
            g_mock.lastSpellPatchDocJson.find("\"op\": \"add\"") != std::string::npos &&
            g_mock.lastSpellPatchDocJson.find("\"op\": \"remove\"") != std::string::npos,
      "SpellEditorBuilder::BuildPatchJson serializes spell fields and effect operations");
  }

  void TestLocaleIndependentJsonFormatting()
  {
    const char* prev = std::setlocale(LC_NUMERIC, nullptr);
    const std::string savedLocale = prev ? prev : "C";
    const char* commaLocales[] = { "de-DE", "German_Germany.1252", "fr-FR", "ru-RU" };
    bool switched = false;
    for (const char* loc : commaLocales) {
      if (std::setlocale(LC_NUMERIC, loc) != nullptr) {
        switched = true;
        break;
      }
    }

    const std::string profJson = Firebird::SDK::ProfileBuilder()
      .TurnRate(125.5f)
      .LaunchDelay(0.25f)
      .GhostColors({ 0.75f, 0.5f, 0.25f, 0.9f }, { 0.1f, 0.2f, 0.3f, 0.0f }, 3.5f, 0.8f, 2.2f)
      .BuildJson();
    const std::string patchJson = Firebird::SDK::SpellEditorBuilder(0x1C789u)
      .ChargeTime(0.35f)
      .ModifyEffect(0, 12.75f)
      .BuildPatchJson();

    std::setlocale(LC_NUMERIC, savedLocale.c_str());

    Check(profJson.find("125.5") != std::string::npos && profJson.find("0.25") != std::string::npos &&
            profJson.find("0.75") != std::string::npos && profJson.find("125,5") == std::string::npos,
      "ProfileBuilder uses '.' decimal separator regardless of C locale");
    Check(patchJson.find("0.35") != std::string::npos && patchJson.find("12.75") != std::string::npos &&
            patchJson.find("12,75") == std::string::npos,
      "SpellEditorBuilder uses '.' decimal separator regardless of C locale");
    (void)switched;
  }

  void TestGuardianAndLaunchBuilders()
  {
    g_mock = {};
    const auto api = MakeMockApi();

    const auto gRes = Firebird::SDK::GuardianBuilder(0x050008A1u, 0x05000803u)
      .EnhancementSpell(0x050008A2u)
      .GuardianProjectile(0x050008A7u)
      .QuotaGlobal(0x050008AAu)
      .SpawnInterval(2.5f)
      .EnemyRadius(1600.0f)
      .Register(&api);
    Check(gRes == FirebirdResult_Ok, "GuardianBuilder::Register succeeds");
    Check(g_mock.lastGuardian.structSize == sizeof(FirebirdGuardianDesc), "GuardianBuilder sets structSize");
    Check(g_mock.lastGuardian.enhancementEffectId == 0x050008A1u && g_mock.lastGuardian.attackSpellId == 0x05000803u,
      "GuardianBuilder sets required FormIDs");
    Check(g_mock.lastGuardian.enhancementSpellId == 0x050008A2u && g_mock.lastGuardian.guardianProjectileId == 0x050008A7u &&
          g_mock.lastGuardian.quotaGlobalId == 0x050008AAu,
      "GuardianBuilder sets optional FormIDs");
    Check(Near(g_mock.lastGuardian.spawnIntervalSec, 2.5f) && Near(g_mock.lastGuardian.enemyRadius, 1600.0f),
      "GuardianBuilder sets spawnInterval and enemyRadius");

    std::uint32_t handle = 0;
    const auto lRes = Firebird::SDK::LaunchBuilder(0x14u, 0x05000803u)
      .Target(0x00019999u)
      .Origin(10.0f, 20.0f, 30.0f)
      .Angles(-0.1f, 1.5f)
      .OverrideTurnRate(240.0f)
      .OverrideSpeed(900.0f)
      .OverrideFlightMode(FirebirdPlayerFlightMode_Combat)
      .Launch(&api, &handle);
    Check(lRes == FirebirdResult_Ok && handle == 0x10042u, "LaunchBuilder::Launch returns handle");
    Check(g_mock.lastLaunch.casterFormId == 0x14u && g_mock.lastLaunch.spellFormId == 0x05000803u &&
          g_mock.lastLaunch.forcedTargetFormId == 0x00019999u,
      "LaunchBuilder forwards caster, spell, and forcedTarget");
    Check((g_mock.lastLaunch.flags & FirebirdLaunch_Origin) != 0 && Near(g_mock.lastLaunch.originZ, 30.0f),
      "LaunchBuilder sets origin flag and coordinates");
    Check((g_mock.lastLaunch.flags & FirebirdLaunch_TurnRate) != 0 && Near(g_mock.lastLaunch.overrideTurnRateDegPerSec, 240.0f),
      "LaunchBuilder sets turnRate override");
    Check((g_mock.lastLaunch.flags & FirebirdLaunch_FlightMode) != 0 &&
          g_mock.lastLaunch.overrideFlightMode == FirebirdPlayerFlightMode_Combat,
      "LaunchBuilder sets flightMode override");
  }

  void TestMessagingHandshake()
  {
    const auto api = MakeMockApi();
    MockMessaging okMsg{ &api, true };
    const auto* got = Firebird::SDK::RequestViaMessaging(&okMsg);
    Check(got == &api, "RequestViaMessaging returns FirebirdApiV1 on valid handshake");

    MockMessaging failMsg{ &api, false };
    Check(Firebird::SDK::RequestViaMessaging(&failMsg) == nullptr,
      "RequestViaMessaging returns nullptr when dispatch fails");

    Check(Firebird::SDK::RequestViaMessaging(&okMsg, 99u) == nullptr,
      "RequestViaMessaging returns nullptr when requested version is newer");
    Check(Firebird::SDK::RequestViaMessaging<MockMessaging>(nullptr) == nullptr,
      "RequestViaMessaging handles null messaging pointer");
  }
}

int main()
{
  TestAbiConstants();
  TestProfileBuilder();
  TestSpellEditorBuilder();
  TestLocaleIndependentJsonFormatting();
  TestGuardianAndLaunchBuilders();
  TestMessagingHandshake();

  if (failures != 0) {
    std::fprintf(stderr, "ApiHeaderTests: %d failure(s)\n", failures);
    return 1;
  }
  std::puts("ApiHeaderTests: all contracts passed");
  return 0;
}
