#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "analysis/analyzer.hpp"
#include "test.hpp"

using namespace memscope;

namespace {

ScanReport scan(const std::string& code) { return StaticAnalyzer(defaultRules()).analyze("t", {{"t.cpp", code}}); }

int count(const std::string& code, const std::string& rule) {
    const auto report = scan(code);
    return static_cast<int>(std::count_if(report.findings.begin(), report.findings.end(),
                                          [&](const Finding& f) { return f.rule == rule; }));
}

std::uint64_t sizeOfType(const ScanReport& report, const std::string& name) {
    for (const auto& type : report.types)
        if (type.name == name) return type.size;
    return 0;
}

// The same code is both compiled and analyzed as text.
#define SAMPLE_TYPES                                                                                        \
    constexpr int kCount = 4 * 8;                                                                           \
    enum class Mode : std::uint8_t { A, B };                                                                \
    struct Plain { char a; double b; char c; int d; short e; };                                             \
    struct Bits { unsigned x : 3; unsigned y : 5; unsigned z : 30; };                                       \
    struct Nested { Plain items[3]; Mode mode; std::string name; std::vector<int> values; };                \
    struct Shape { virtual ~Shape() = default; virtual int area() const { return 0; } int id; };            \
    struct Square : public Shape { int area() const override { return side; } int side; char tag[kCount]; }; \
    union Either { double d; char raw[20]; };                                                               \
    struct Empty { void nothing() {} };                                                                     \
    class Mixed { public: int *p, q; std::map<std::string, std::vector<int>> index;                         \
        std::unique_ptr<Plain> owner; std::array<Plain, 2> pair; std::optional<double> maybe;               \
        std::atomic<bool> flag{false}; std::variant<int, std::string> choice; const char* text = "}";       \
        static int shared; int get() const { return q; } struct Inner { long long v; } inner; };

#define TO_TEXT_IMPL(...) #__VA_ARGS__
#define TO_TEXT(x) TO_TEXT_IMPL(x)
SAMPLE_TYPES

}  // namespace

TEST(type_sizes_match_compiler) {
    const auto report = scan(TO_TEXT(SAMPLE_TYPES));
    CHECK_EQ(sizeOfType(report, "Plain"), sizeof(Plain));
    CHECK_EQ(sizeOfType(report, "Bits"), sizeof(Bits));
    CHECK_EQ(sizeOfType(report, "Nested"), sizeof(Nested));
    CHECK_EQ(sizeOfType(report, "Shape"), sizeof(Shape));
#ifndef _MSC_VER
    // The Itanium ABI may reuse base class padding; the estimate is an upper bound.
    CHECK(sizeOfType(report, "Square") >= sizeof(Square) && sizeOfType(report, "Square") <= sizeof(Square) + 8);
#endif
    CHECK_EQ(sizeOfType(report, "Either"), sizeof(Either));
    CHECK_EQ(sizeOfType(report, "Empty"), sizeof(Empty));
    CHECK_EQ(sizeOfType(report, "Mixed"), sizeof(Mixed));
}

TEST(padding_is_reported) {
    const auto report = scan("struct P { char a; double b; char c; };");
    CHECK_EQ(report.types.at(0).size, 24u);
    CHECK_EQ(report.types.at(0).waste(), 8u);
}

TEST(static_stack_and_heap_are_measured) {
    const auto report = scan(R"(
        #define SIZE (2 * 1024)
        static char gBuffer[SIZE];
        extern int gElsewhere;
        int declared(int);
        void f() {
            static int counter[10];
            char local[512];
            auto p = std::make_unique<double[]>(100);
            std::vector<int> v(1000, 7);
            free(malloc(16 << 2));
        })");
    CHECK_EQ(report.total.staticBytes, 2048u + 40u);
    CHECK(report.total.stackBytes >= 512 + sizeof(std::vector<int>));
    CHECK_EQ(report.total.heapBytes, 800u + 4000u + 64u);
}

TEST(local_leaks) {
    CHECK_EQ(count("void f(){ int* p = new int; *p = 1; }", "local-leak"), 1);
    CHECK_EQ(count("void f(){ auto* p = (char*)malloc(10); memset(p, 0, 10); }", "local-leak"), 1);
    CHECK_EQ(count("void f(){ auto p = static_cast<char*>(std::malloc(10)); p[0] = 1; }", "local-leak"), 1);
    CHECK_EQ(count("struct A{ void f(){ int* p = new int[4]; p[0]=1; } };", "local-leak"), 1);
    CHECK_EQ(count("struct A{ A(): x{1}, y(2) { int* p = new int; } int x, y; };", "local-leak"), 1);
}

TEST(local_ownership_is_respected) {
    CHECK(scan("void f(){ int* p = new int; delete p; }").findings.empty());
    CHECK(scan("int* f(){ int* p = new int; return p; }").findings.empty());
    CHECK(scan("void f(){ int* p = new int; owner.adopt(p); }").findings.empty());
    CHECK(scan("void f(){ int* p = new int; std::unique_ptr<int> u(p); }").findings.empty());
    CHECK(scan("void f(){ int* p = new int; gPointer = p; }").findings.empty());
    CHECK(scan("void f(){ int* p = new int; gRaw = (char*)p; }").findings.empty());
    CHECK(scan("void f(){ T** p = new T*[3]; delete p[0]; delete[] p; }").findings.empty());
    CHECK(scan("int& f(){ static int* p = new int; return *p; }").findings.empty());
    CHECK(scan("void f(){ std::unique_ptr<int> p(new int); }").findings.empty());
    CHECK(scan("void f(){ alignas(8) char b[8]; auto* p = new (b) int; p->~T(); }").findings.empty());
    CHECK(scan("void f(){ // int* p = new int;\n const char* s = \"new int;\"; }").findings.empty());
}

TEST(early_exit_and_mismatch) {
    CHECK_EQ(count("int f(int a){ int* p = new int; if (a > 3 && a < 9 && a != 5) return 1; delete p; return 0; }",
                   "early-exit-leak"), 1);
    CHECK_EQ(count("int f(){ char* p = (char*)malloc(9); if (!p) return 1; free(p); return 0; }", "early-exit-leak"), 0);
    CHECK_EQ(count("void f(){ int* p = new int[3]; delete p; }", "mismatched-free"), 1);
    CHECK_EQ(count("void f(){ int* p = new int[3]; delete[] p; }", "mismatched-free"), 0);
    CHECK_EQ(count("void f(){ int* p = new int; free(p); }", "mismatched-free"), 1);
}

TEST(member_discard_realloc_stack) {
    CHECK_EQ(count("struct A{ A(){ m = new int; } int* m; };", "member-leak"), 1);
    CHECK_EQ(count("struct A{ A(){ m = new int; } ~A(){ delete m; } int* m; };", "member-leak"), 0);
    CHECK_EQ(count("void f(){ new int; }", "discarded-allocation"), 1);
    CHECK_EQ(count("void f(char* p){ p = (char*)realloc(p, 20); free(p); }", "realloc-overwrite"), 1);
    CHECK_EQ(count("void f(){ char big[1024 * 1024]; }", "large-stack"), 1);
}

TEST(conditional_and_broken_code_is_survivable) {
    const auto report = scan("#if 0\nstruct No { int x; };\n#else\nstruct Yes { int x; };\n#endif\n"
                             "#ifdef A\nvoid f() {\n#else\nvoid f(int) {\n#endif\n}\nstruct After { char c; };");
    CHECK_EQ(sizeOfType(report, "No"), 0u);
    CHECK_EQ(sizeOfType(report, "Yes"), 4u);
    CHECK_EQ(sizeOfType(report, "After"), 1u);
    for (const char* broken : {"{", "}", "struct", "struct A {", "void f( {", "a<b<c", "new", "int x[", "\"abc", "/*",
                               "R\"(", "#if 0", "#define", "struct A : {", "struct R { R r; };", "using A = B; using B = A; A x;",
                               "#define A B+B\n#define B A+A\nint x[A];", "enum", "typedef", "template<", "::", "void f(){ p = new", "void f(){ malloc(", "= new int;",
                               "constexpr int N = N; int a[N];", "int a[1/0]; int b[99999999999999999999*9];"})
        scan(broken);
}
