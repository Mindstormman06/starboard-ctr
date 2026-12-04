#pragma once

#include <cstdint>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace Sm3dlNativeGame {
struct GameLanguage {
  std::string Code;
  std::string Label;
  uint8_t SystemId;
};

// Reads native menu resources and populated QM message slots, not ROM
// filenames.
std::vector<GameLanguage>
DetectGameLanguages(const std::filesystem::path &romfs, uint64_t offset = 0,
                    uint64_t size = 0);
nlohmann::json GameLanguageDocument(const std::vector<GameLanguage> &languages,
                                    const std::string &selected = "en");

class GameLanguageSettings {
public:
  // earlierPath: the file of the builds before the rename. It is read only
  // when path does not exist yet and is never written, so an earlier build
  // started afterwards (the fallback NRO) still finds its own file.
  GameLanguageSettings(std::filesystem::path path,
                       std::vector<GameLanguage> available,
                       std::filesystem::path earlierPath = {});
  bool Select(const std::string &code);
  uint8_t SystemId() const;
  const std::vector<GameLanguage> &Available() const { return mAvailable; }
  const std::string &Selected() const { return mSelected; }
  const std::string &BootLanguage() const { return mBootLanguage; }
  const std::string &Error() const { return mError; }

private:
  std::filesystem::path mPath;
  std::vector<GameLanguage> mAvailable;
  std::string mSelected, mBootLanguage, mError;
};
} // namespace Sm3dlNativeGame
