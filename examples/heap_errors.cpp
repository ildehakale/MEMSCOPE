// Every kind of heap misuse the agent can see (use --guard for the overflow).
#include <cstdlib>
#include <cstring>

int main() {
    int* many = new int[4];
    delete many;  // should be delete[]

    int* one = new int;
    std::free(one);  // should be delete

    char* text = static_cast<char*>(std::malloc(10));
    volatile std::size_t length = 12;
    std::memset(text, 0, length);  // two bytes too many
    std::free(text);

    void* volatile twice = std::malloc(5000);
    std::free(twice);
    std::free(twice);
}
