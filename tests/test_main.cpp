#include "test.hpp"

int main() {
    for (const auto& item : test::cases()) {
        const int before = test::failures();
        item.body();
        std::cout << (test::failures() == before ? "ok    " : "HATA  ") << item.name << std::endl;
    }
    return test::failures() == 0 ? 0 : 1;
}
