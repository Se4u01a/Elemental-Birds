#pragma once

#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <system_error>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>

namespace Firebird::ProfileFile
{
  [[nodiscard]] inline std::error_code Replace(const std::filesystem::path& file, std::string_view text)
  {
    std::error_code error;
    // MO2 can route the installed profile and newly created files to different directories.
    // Stage beside the resolved profile so the replacement stays on the same filesystem.
    const auto destination = std::filesystem::canonical(file, error);
    if (error) {
      return error;
    }

    auto temp = destination;
    temp += L".firebird." + std::to_wstring(::GetCurrentProcessId()) + L".tmp";
    std::ofstream out(temp, std::ios::binary | std::ios::trunc);
    if (!out) {
      return std::make_error_code(std::errc::io_error);
    }
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    out.close();
    if (out) {
      std::filesystem::rename(temp, destination, error);
      if (error) {
        // MO2 USVFS can route newly created temp files to Overwrite and deny cross-overlay rename.
        // Fall back to overwriting the target file in place after temp write already succeeded.
        const auto writeInPlace = [text](const std::filesystem::path& target) {
          std::ofstream direct(target, std::ios::binary | std::ios::trunc);
          if (!direct) {
            return false;
          }
          direct.write(text.data(), static_cast<std::streamsize>(text.size()));
          direct.flush();
          return static_cast<bool>(direct);
        };
        if (writeInPlace(destination) || (destination != file && writeInPlace(file))) {
          error.clear();
        }
      }
    } else {
      error = std::make_error_code(std::errc::io_error);
    }
    std::error_code cleanupError;
    std::filesystem::remove(temp, cleanupError);
    return error;
  }
}
