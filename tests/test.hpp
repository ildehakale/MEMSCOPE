#pragma once
#include <functional>
#include <iostream>
#include <string>
#include <vector>

// Tiny test framework without dependencies.
namespace test {

struct Case {
    std::string name;
    std::function<void()> body;
};
inline std::vector<Case>& cases() {
    static std::vector<Case> all;
    return all;
}
inline int& failures() {
    static int count = 0;
    return count;
}
struct Registrar {
    Registrar(const char* name, std::function<void()> body) { cases().push_back({name, std::move(body)}); }
};

template <class A, class B>
void equal(const A& actual, const B& expected, const char* text, int line) {
    if (actual == expected) return;
    ++failures();
    std::cerr << "  line " << line << ": " << text << " = " << actual << ", expected " << expected << "\n";
}

}  // namespace test

#define TEST(name)                                              \
    static void name();                                         \
    static const test::Registrar name##_registrar(#name, name); \
    static void name()
#define CHECK(condition) test::equal(static_cast<bool>(condition), true, #condition, __LINE__)
#define CHECK_EQ(actual, expected) test::equal(actual, expected, #actual, __LINE__)
