#include "cli/commands.hpp"

namespace memscope {

std::vector<std::unique_ptr<ICommand>> allCommands() {
    std::vector<std::unique_ptr<ICommand>> commands;
    commands.push_back(makeScanCommand());
    commands.push_back(makeRunCommand());
    commands.push_back(makeCheckCommand());
    commands.push_back(makeAttachCommand());
    commands.push_back(makeReportCommand());
    commands.push_back(makeGrowthCommand());
    return commands;
}

}  // namespace memscope
