#pragma once
#include <string>
#include <vector>

#include "analysis/type_sizer.hpp"

namespace memscope {

// Whether this build contains libclang support.
bool hasClang();
// Exact type layouts from libclang. Uses compile_commands.json from
// `buildDirectory` when present. Throws if libclang is not built in.
TypeLayouts readClangLayouts(const std::string& root, const std::vector<std::string>& files,
                             const std::string& buildDirectory);

}  // namespace memscope
