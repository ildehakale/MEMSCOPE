#pragma once
#include <memory>
#include <string>

#include "platform/process.hpp"

namespace memscope {

// Watched process: launched by us or already running.
class ITarget {
public:
    virtual ~ITarget() = default;
    virtual Pid pid() const = 0;
    virtual const std::string& label() const = 0;
    virtual std::optional<ExitInfo> poll() = 0;
    virtual void stop() = 0;       // graceful stop
    virtual void forceStop() = 0;
    virtual bool owned() const = 0;
};

class LaunchedTarget final : public ITarget {
public:
    LaunchedTarget(std::unique_ptr<IProcess> process, std::string label)
        : process_(std::move(process)), label_(std::move(label)) {}
    Pid pid() const override { return process_->pid(); }
    const std::string& label() const override { return label_; }
    std::optional<ExitInfo> poll() override { return process_->poll(); }
    void stop() override { process_->terminate(); }
    void forceStop() override { process_->kill(); }
    bool owned() const override { return true; }

private:
    std::unique_ptr<IProcess> process_;
    std::string label_;
};

// An attached process is only read, never touched.
class AttachedTarget final : public ITarget {
public:
    AttachedTarget(const IProcessProbe& probe, Pid pid, std::string label)
        : probe_(probe), pid_(pid), label_(std::move(label)) {}
    Pid pid() const override { return pid_; }
    const std::string& label() const override { return label_; }
    std::optional<ExitInfo> poll() override {
        return probe_.read(pid_) ? std::nullopt : std::optional(ExitInfo{});
    }
    void stop() override {}
    void forceStop() override {}
    bool owned() const override { return false; }

private:
    const IProcessProbe& probe_;
    Pid pid_;
    std::string label_;
};

}  // namespace memscope
