// Leaks on purpose.
#include <cstring>
#include <string>
#include <vector>

struct Packet {
    bool urgent;
    double timestamp;
    bool encrypted;
    char payload[1000];
};

Packet* gLatest = nullptr;  // reachable: not a leak

void loseSinglePacket() {
    auto* packet = new Packet{};
    packet->timestamp = 1.0;
}

void loseBuffers(int count) {
    for (int i = 0; i < count; ++i) {
        char* buffer = new char[2048];
        std::memset(buffer, 1, 2048);
    }
}

int main() {
    std::vector<std::string> healthy(100, std::string(200, 'x'));
    gLatest = new Packet{};
    loseSinglePacket();
    loseBuffers(10);
    return healthy.size() == 100 ? 0 : 1;
}
