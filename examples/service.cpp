// Service simulation: service [leak|stable] [seconds]
#include <chrono>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>

std::vector<std::string*> gSessions;  // sessions that are never cleaned up

void handleRequest(bool leak, int tick) {
    // Fluctuating temporary load
    std::vector<char> scratch(static_cast<std::size_t>(1 + tick % 6) * 1024 * 1024, 'x');
    if (leak) gSessions.push_back(new std::string(256 * 1024, 's'));
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
}

int main(int argc, char** argv) {
    const bool leak = argc > 1 && std::string(argv[1]) == "leak";
    const int seconds = argc > 2 ? std::atoi(argv[2]) : 30;
    for (int tick = 0; tick < seconds * 20; ++tick) handleRequest(leak, tick);
}
