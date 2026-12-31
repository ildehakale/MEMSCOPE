// Many short-lived allocations of mixed sizes.
#include <memory>
#include <string>
#include <vector>

int main() {
    std::vector<std::string> kept;
    for (int i = 0; i < 200000; ++i) {
        std::string text(static_cast<std::size_t>(32 + i % 2000), 'x');
        if (i % 100 == 0) kept.push_back(std::move(text));
    }
    return kept.size() == 2000 ? 0 : 1;
}
