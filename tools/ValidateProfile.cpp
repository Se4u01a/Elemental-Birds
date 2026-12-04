#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>

import Firebird.Config;

int main(int argc, char** argv)
{
  if (argc != 2) return 2;
  std::ifstream input(argv[1], std::ios::binary);
  if (!input) return 2;
  std::string text{ std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>() };
  const auto profiles = Firebird::Config::ParseProfilesJson(text);
  if (!profiles) {
    std::fprintf(stderr, "%s: %s\n", argv[1], profiles.error().message.c_str());
    return 1;
  }
  return 0;
}
