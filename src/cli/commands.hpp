#pragma once
#include <memory>
#include <string>
#include <vector>

namespace memscope {

class ICommand {
public:
    virtual ~ICommand() = default;
    virtual std::string name() const = 0;
    virtual int execute(const std::vector<std::string>& args) = 0;
};

std::unique_ptr<ICommand> makeScanCommand();
std::unique_ptr<ICommand> makeRunCommand();
std::unique_ptr<ICommand> makeCheckCommand();
std::unique_ptr<ICommand> makeAttachCommand();
std::unique_ptr<ICommand> makeReportCommand();
std::unique_ptr<ICommand> makeGrowthCommand();

// New commands are registered only here.
std::vector<std::unique_ptr<ICommand>> allCommands();

}  // namespace memscope
