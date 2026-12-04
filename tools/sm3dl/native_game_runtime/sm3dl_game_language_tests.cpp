// Tests of the game language file (sm3dl_game_language.h): reading it must not
// throw (on the Switch build a thrown exception ends the program even when it
// is caught), the file of the builds before the rename is accepted and
// rewritten in the current format, and a file in an unknown format or with
// broken JSON is kept as it is and reported through Error().
#include "sm3dl_game_language.h"
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
using Sm3dlNativeGame::GameLanguage;
using Sm3dlNativeGame::GameLanguageSettings;
namespace {
int gFailures = 0;
void Require(bool condition, const char* what) {
    if (!condition) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++gFailures;
    }
}
std::string ReadAll(const std::filesystem::path& path) {
    std::ifstream file(path);
    std::stringstream text;
    text << file.rdbuf();
    return text.str();
}
void WriteAll(const std::filesystem::path& path, const std::string& text) {
    std::ofstream file(path, std::ios::trunc);
    file << text;
}
std::string Legacy() {
    static constexpr char kPort[] = {'t', 'r', 'i', 'a', 'e', 'v', 'u', 'm'};
    return std::string(kPort, sizeof(kPort)) + "_game_language_v1";
}
const std::vector<GameLanguage> kLanguages{{"en", "English", 1U}, {"fr", "French", 2U}};
// Constructs the settings and reports any exception as a failure.
bool Construct(const std::filesystem::path& path, GameLanguageSettings** out) {
    try {
        *out = new GameLanguageSettings(path, kLanguages);
        return true;
    } catch (...) {
        return false;
    }
}
}  // namespace

int main() {
    const auto root = std::filesystem::temp_directory_path() /
                      ("sm3dl_game_language_tests_" + std::to_string(std::rand()));
    std::filesystem::create_directories(root);
    const auto path = root / "game_language.json";

    {  // No file: the first language, and the file is written in the current format.
        GameLanguageSettings* settings = nullptr;
        Require(Construct(path, &settings), "no file: threw");
        if (settings != nullptr) {
            Require(settings->Selected() == "en" && settings->Error().empty(), "no file: not en without error");
            Require(ReadAll(path).find("\"sm3dl_game_language_v1\"") != std::string::npos, "no file: not written");
            delete settings;
        }
    }
    {  // The format of the builds before the rename: accepted and rewritten.
        WriteAll(path, "{\"format\": \"" + Legacy() + "\", \"selected\": \"fr\"}");
        GameLanguageSettings* settings = nullptr;
        Require(Construct(path, &settings), "legacy format: threw");
        if (settings != nullptr) {
            Require(settings->Selected() == "fr" && settings->BootLanguage() == "fr", "legacy format: fr not kept");
            Require(settings->Error().empty(), "legacy format: error reported");
            Require(settings->SystemId() == 2U, "legacy format: system id");
            const auto text = ReadAll(path);
            Require(text.find("\"sm3dl_game_language_v1\"") != std::string::npos && text.find(Legacy()) == std::string::npos,
                    "legacy format: not rewritten in the current format");
            delete settings;
        }
    }
    {  // The current format.
        WriteAll(path, "{\"format\": \"sm3dl_game_language_v1\", \"selected\": \"fr\"}");
        GameLanguageSettings* settings = nullptr;
        Require(Construct(path, &settings), "current format: threw");
        if (settings != nullptr) {
            Require(settings->Selected() == "fr" && settings->Error().empty(), "current format: fr not kept");
            delete settings;
        }
    }
    {  // An unknown format: first language, error, the file left as it is.
        const std::string text = "{\"format\": \"unknown_v1\", \"selected\": \"fr\"}";
        WriteAll(path, text);
        GameLanguageSettings* settings = nullptr;
        Require(Construct(path, &settings), "unknown format: threw");
        if (settings != nullptr) {
            Require(settings->Selected() == "en" && !settings->Error().empty(), "unknown format: no error or not en");
            Require(ReadAll(path) == text, "unknown format: file changed");
            delete settings;
        }
    }
    {  // Broken JSON: first language, error, the file left as it is.
        const std::string text = "{\"format\": ";
        WriteAll(path, text);
        GameLanguageSettings* settings = nullptr;
        Require(Construct(path, &settings), "broken JSON: threw");
        if (settings != nullptr) {
            Require(settings->Selected() == "en" && !settings->Error().empty(), "broken JSON: no error or not en");
            Require(ReadAll(path) == text, "broken JSON: file changed");
            delete settings;
        }
    }
    {  // No selected language, or one that is not a string.
        for (const std::string text : {std::string("{\"format\": \"sm3dl_game_language_v1\"}"),
                                       std::string("{\"format\": \"sm3dl_game_language_v1\", \"selected\": 7}"),
                                       std::string("[1, 2, 3]")}) {
            WriteAll(path, text);
            GameLanguageSettings* settings = nullptr;
            Require(Construct(path, &settings), "bad selected: threw");
            if (settings != nullptr) {
                Require(settings->Selected() == "en" && !settings->Error().empty(), "bad selected: no error or not en");
                delete settings;
            }
        }
    }
    const auto earlier = root / "game_language_earlier.json";
    {  // The earlier build's file beside a missing new one: read, left exactly as it is,
       // and the selection written to the new file in the current format.
        std::error_code ignored;
        std::filesystem::remove(path, ignored);
        const std::string text = "{\"format\": \"" + Legacy() + "\", \"selected\": \"fr\"}";
        WriteAll(earlier, text);
        GameLanguageSettings* settings = nullptr;
        try {
            settings = new GameLanguageSettings(path, kLanguages, earlier);
        } catch (...) {
            Require(false, "earlier file: threw");
        }
        if (settings != nullptr) {
            Require(settings->Selected() == "fr" && settings->Error().empty(), "earlier file: fr not taken");
            Require(ReadAll(earlier) == text, "earlier file: changed");
            Require(ReadAll(path).find("\"sm3dl_game_language_v1\"") != std::string::npos &&
                        ReadAll(path).find("\"fr\"") != std::string::npos,
                    "earlier file: new file not written with fr");
            delete settings;
        }
    }
    {  // Both files: the new one wins and the earlier one is left as it is.
        WriteAll(path, "{\"format\": \"sm3dl_game_language_v1\", \"selected\": \"en\"}");
        const std::string text = "{\"format\": \"" + Legacy() + "\", \"selected\": \"fr\"}";
        WriteAll(earlier, text);
        GameLanguageSettings* settings = nullptr;
        try {
            settings = new GameLanguageSettings(path, kLanguages, earlier);
        } catch (...) {
            Require(false, "both files: threw");
        }
        if (settings != nullptr) {
            Require(settings->Selected() == "en", "both files: the earlier file won");
            Require(ReadAll(earlier) == text, "both files: earlier file changed");
            delete settings;
        }
    }
    {  // An earlier file in an unknown format: the first language, the new file written,
       // the earlier file left as it is.
        std::error_code ignored;
        std::filesystem::remove(path, ignored);
        const std::string text = "{\"format\": \"unknown_v1\", \"selected\": \"fr\"}";
        WriteAll(earlier, text);
        GameLanguageSettings* settings = nullptr;
        try {
            settings = new GameLanguageSettings(path, kLanguages, earlier);
        } catch (...) {
            Require(false, "earlier unknown: threw");
        }
        if (settings != nullptr) {
            Require(settings->Selected() == "en", "earlier unknown: not en");
            Require(ReadAll(earlier) == text, "earlier unknown: earlier file changed");
            Require(std::filesystem::exists(path), "earlier unknown: new file not written");
            delete settings;
        }
    }
    std::error_code error;
    std::filesystem::remove_all(root, error);
    if (gFailures == 0) std::printf("sm3dl_game_language_tests: all passed\n");
    return gFailures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
