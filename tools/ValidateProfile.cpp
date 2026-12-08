#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>

import Firebird.Config;

int main(int argc, char** argv)
{
  bool profilesOnly = false;
  bool iniMode = false;
  const char* filePath = nullptr;

  for (int i = 1; i < argc; ++i) {
    const std::string_view arg = argv[i];
    if (arg == "--profiles-only") {
      profilesOnly = true;
    } else if (arg == "--ini") {
      iniMode = true;
    } else if (!filePath) {
      filePath = argv[i];
    } else {
      std::fprintf(stderr, "Usage: Firebird.ValidateProfile [--profiles-only|--ini] <file>\n");
      return 2;
    }
  }

  if (!filePath || (profilesOnly && iniMode)) {
    std::fprintf(stderr, "Usage: Firebird.ValidateProfile [--profiles-only|--ini] <file>\n");
    return 2;
  }

  std::ifstream input(filePath, std::ios::binary);
  if (!input) {
    std::fprintf(stderr, "%s: cannot open file\n", filePath);
    return 2;
  }
  const std::string text{ std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>() };

  if (iniMode) {
    const auto parsed = Firebird::Config::ParseGlobalIni(text);
    if (!parsed.warnings.empty()) {
      for (const auto& warning : parsed.warnings) {
        std::fprintf(stderr, "%s: %s\n", filePath, warning.c_str());
      }
      return 1;
    }
    return 0;
  }

  if (profilesOnly) {
    const auto profiles = Firebird::Config::ParseProfilesJson(text);
    if (!profiles) {
      std::fprintf(stderr, "%s: %s\n", filePath, profiles.error().message.c_str());
      return 1;
    }
    return 0;
  }

  const auto bundle = Firebird::Config::ParseProfileBundleJson(text);
  if (!bundle) {
    std::fprintf(stderr, "%s: %s\n", filePath, bundle.error().message.c_str());
    return 1;
  }
  return 0;
}
