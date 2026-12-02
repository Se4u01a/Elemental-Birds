module;

#include "PCH.h"
#include <spdlog/sinks/basic_file_sink.h>

export module Firebird.Logger;

export namespace Firebird::Logging
{
  inline bool SetupLog()
  {
    const auto directory = SKSE::log::log_directory();
    if (!directory) {
      return false;
    }

    try {
      const auto path = *directory / "Firebird.log";
#ifdef SPDLOG_WCHAR_FILENAMES
      auto sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(path.native(), true);
#else
      auto sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(path.string(), true);
#endif
      auto log = std::make_shared<spdlog::logger>("Firebird", std::move(sink));
      log->set_pattern("[%Y-%m-%d %T.%e] [%l] %v");
#ifdef FIREBIRD_DIAGNOSTICS
      log->set_level(spdlog::level::debug);
      log->flush_on(spdlog::level::debug);
#else
      log->set_level(spdlog::level::info);
      log->flush_on(spdlog::level::info);
#endif
      spdlog::set_default_logger(std::move(log));
      return true;
    } catch (const spdlog::spdlog_ex&) {
      return false;
    }
  }
}
