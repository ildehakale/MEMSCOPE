#include <atomic>
#include <csignal>
#include <random>
#include <stdexcept>

#include "core/messages.hpp"
#include "platform/system.hpp"

namespace memscope {
namespace {
std::atomic<bool> gStop{false};
extern "C" void onStopSignal(int) { gStop = true; }
}  // namespace

TempDirectory::TempDirectory() {
    std::random_device random;
    const auto base = std::filesystem::temp_directory_path();
    for (int attempt = 0; attempt < 16; ++attempt) {
        auto candidate = base / ("memscope-" + std::to_string(random()) + std::to_string(random()));
        if (std::filesystem::create_directory(candidate)) {
            std::error_code ignored;
            std::filesystem::permissions(candidate, std::filesystem::perms::owner_all, ignored);
            path_ = std::move(candidate);
            return;
        }
    }
    throw std::runtime_error(t("cannot create a temporary folder"));
}

TempDirectory::~TempDirectory() {
    std::error_code ignored;
    std::filesystem::remove_all(path_, ignored);
}

void StopSignal::install() {
    std::signal(SIGINT, onStopSignal);
    std::signal(SIGTERM, onStopSignal);
}

bool StopSignal::requested() { return gStop; }

}  // namespace memscope
