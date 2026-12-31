#pragma once
#include <cstddef>

namespace memscope::agent {

// The C library's own functions, bypassing our malloc hooks.
void* realMalloc(std::size_t size);
void realFree(void* pointer);

}  // namespace memscope::agent
