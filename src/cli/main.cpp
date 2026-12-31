#include <exception>
#include <iostream>

#include "cli/arguments.hpp"
#include "cli/commands.hpp"
#include "cli/help.hpp"
#include "core/messages.hpp"
#include "report/verdict.hpp"
#include "ui/terminal.hpp"

int main(int argc, char** argv) {
    memscope::setLanguage(memscope::detectLanguage());
    const memscope::Terminal terminal;  // enables UTF-8 on Windows
    const std::vector<std::string> args(argv + (argc > 0 ? 1 : 0), argv + argc);
    if (args.empty() || args[0] == "help" || args[0] == "--help" || args[0] == "-h") {
        terminal.write(memscope::helpText());
        return args.empty() ? memscope::kError : memscope::kOk;
    }
    if (args[0] == "--version") {
        terminal.write("memscope " MEMSCOPE_VERSION "\n");
        return memscope::kOk;
    }
    try {
        for (const auto& command : memscope::allCommands())
            if (command->name() == args[0]) return command->execute({args.begin() + 1, args.end()});
        std::cerr << memscope::t("error: unknown command '{}' (memscope --help)", {args[0]}) << "\n";
    } catch (const std::exception& error) {
        std::cerr << memscope::t("error: {}", {error.what()}) << "\n";
    }
    return memscope::kError;
}
