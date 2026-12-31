#include "core/messages.hpp"

#include <cstdlib>
#include <unordered_map>

#ifdef _WIN32
#include <windows.h>
#endif

namespace memscope {
namespace {
Language gLanguage = Language::English;
}  // namespace

void setLanguage(Language language) { gLanguage = language; }
Language language() { return gLanguage; }

Language detectLanguage() {
    for (const char* name : {"MEMSCOPE_LANG", "LC_ALL", "LC_MESSAGES", "LANG"}) {
        const char* value = std::getenv(name);
        if (value && *value) return std::string(value).rfind("tr", 0) == 0 ? Language::Turkish : Language::English;
    }
#ifdef _WIN32
    if (PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_TURKISH) return Language::Turkish;
#endif
    return Language::English;
}

std::string t(const char* english) {
    if (gLanguage == Language::English) return english;
    static const std::unordered_map<std::string, const char*> catalog(turkishCatalog().begin(), turkishCatalog().end());
    const auto found = catalog.find(english);
    return found == catalog.end() ? english : found->second;
}

std::string t(const char* english, std::initializer_list<std::string> values) {
    const std::string pattern = t(english);
    std::string out;
    std::size_t at = 0;
    for (const std::string& value : values) {
        const std::size_t slot = pattern.find("{}", at);
        if (slot == std::string::npos) break;
        out.append(pattern, at, slot - at).append(value);
        at = slot + 2;
    }
    return out.append(pattern, at, std::string::npos);
}

}  // namespace memscope
