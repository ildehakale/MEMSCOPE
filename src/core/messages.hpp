#pragma once
#include <initializer_list>
#include <string>
#include <utility>
#include <vector>

namespace memscope {

enum class Language { English, Turkish };

void setLanguage(Language language);
Language language();
// MEMSCOPE_LANG first, then the system locale.
Language detectLanguage();

// English text is the key; other languages come from a catalog.
std::string t(const char* english);
// Same, with each {} replaced in order.
std::string t(const char* english, std::initializer_list<std::string> values);

const std::vector<std::pair<const char*, const char*>>& turkishCatalog();

}  // namespace memscope
