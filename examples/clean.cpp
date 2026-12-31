// Leak-free example.
#include <map>
#include <memory>
#include <string>
#include <thread>
#include <vector>

struct Node {
    std::string name;
    std::vector<std::unique_ptr<Node>> children;
};

std::map<int, std::string> gCache;           // destroyed at exit
std::string* gSingleton = new std::string(500, 's');  // reachable

std::unique_ptr<Node> build(int depth) {
    auto node = std::make_unique<Node>();
    node->name = "depth-" + std::to_string(depth) + std::string(64, '.');
    for (int i = 0; depth > 0 && i < 3; ++i) node->children.push_back(build(depth - 1));
    return node;
}

int main() {
    std::vector<std::thread> workers;
    for (int i = 0; i < 4; ++i) workers.emplace_back([] { build(5); });
    for (auto& worker : workers) worker.join();
    for (int i = 0; i < 1000; ++i) gCache[i] = std::string(100, 'c');
    return 0;
}
