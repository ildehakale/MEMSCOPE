#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <thread>

#include "cli/commands.hpp"
#include "cli/common.hpp"
#include "core/messages.hpp"
#include "platform/system.hpp"
#include "report/json.hpp"

namespace memscope {
namespace fs = std::filesystem;
namespace {

// Compiles a snippet and runs it to look for leaks.
class CheckCommand final : public ICommand {
public:
    std::string name() const override { return "check"; }
    int execute(const std::vector<std::string>& raw) override {
        const Arguments args = parseArguments(raw, merge(kMonitorOptions, {"log", "std", "sample"}),
                                              merge(kMonitorFlags, {"kill-on-limit", "guard"}));
        if (args.positional().empty())
            throw UsageError(t("usage: memscope check [options] <file.cpp...> [-- compiler flags]"));
        const TempDirectory workspace;
        const fs::path binary = workspace.path() / "snippet.exe";
        LaunchSpec compile;
        compile.command = compileCommand(args, workspace.path(), binary);
        compile.outputFile = (workspace.path() / "compiler.log").string();
        const auto process = makeProcessLauncher()->launch(compile);
        std::optional<ExitInfo> exit;
        while (!(exit = process->poll())) std::this_thread::sleep_for(std::chrono::milliseconds(20));
        if (exit->code != 0) {
            std::cerr << std::ifstream(compile.outputFile).rdbuf();
            throw std::runtime_error(t("compilation failed"));
        }
        return monitorCommand(args, {binary.string()}, joined(args.positional()));
    }

private:
    // cl is missing in a plain terminal; load the Visual Studio environment first.
    [[maybe_unused]] static std::vector<std::string> viaVisualStudio(const std::vector<std::string>& command,
                                                                     const fs::path& workspace) {
        const std::string script = (workspace / "compile.cmd").string();
        std::string text =
            "@echo off\nchcp 65001 >nul\n"
            "set \"PATH=%PATH%;%ProgramFiles(x86)%\\Microsoft Visual Studio\\Installer\"\n"
            "set \"VSROOT=\"\n"
            "for /f \"delims=\" %%i in ('vswhere -latest -products * -requires "
            "Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath') do set \"VSROOT=%%i\"\n"
            "if not defined VSROOT (\n  echo Visual Studio C++ tools not found\n  exit /b 1\n)\n"
            "call \"%VSROOT%\\VC\\Auxiliary\\Build\\vcvars64.bat\" >nul\n";
        for (const auto& arg : command) {
            text += '"';
            for (const char c : arg) text += c == '%' ? "%%" : std::string(1, c);
            text += "\" ";
        }
        writeText(script, text + "\n");
        return {"cmd", "/d", "/c", script};
    }

    static std::vector<std::string> compileCommand(const Arguments& args, const fs::path& workspace,
                                                   const fs::path& binary) {
        const char* chosen = std::getenv("CXX");
        const std::string standard = args.value("std").value_or("c++17");
        const auto agent = findAgent();
        std::vector<std::string> command;
#if defined(_MSC_VER)
        command = {chosen ? chosen : "cl", "/nologo", "/EHsc", "/Zi", "/MD", "/utf-8", "/std:" + standard,
                   "/Fe" + binary.string(), "/Fo" + workspace.string() + "/", "/Fd" + (workspace / "snippet.pdb").string()};
#else
        (void)workspace;
        command = {chosen ? chosen : "c++", "-std=" + standard, "-g", "-O0", "-pthread", "-o", binary.string()};
#endif
        for (const auto& file : args.positional()) command.push_back(file);
        for (const auto& flag : args.command()) command.push_back(flag);
#if !defined(__linux__)
        // Linux preloads the agent; other systems link it.
        if (!agent) throw std::runtime_error(t("the memscope_agent library was not found"));
        command.push_back(agent->string());
#if defined(__APPLE__)
        command.push_back("-Wl,-rpath," + agent->parent_path().string());
#elif defined(_MSC_VER)
        command.insert(command.end(), {"dbghelp.lib", "/link", "/DEBUG"});
        if (!chosen && !std::getenv("VCINSTALLDIR")) command = viaVisualStudio(command, workspace);
#else
        command.push_back("-ldbghelp");
#endif
#endif
        return command;
    }
};

}  // namespace

std::unique_ptr<ICommand> makeCheckCommand() { return std::make_unique<CheckCommand>(); }

}  // namespace memscope
