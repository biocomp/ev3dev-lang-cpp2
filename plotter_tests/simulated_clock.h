#pragma once

#include <scheduler.h>
#include <functional>
#include <utility>

namespace test_support {
class SimulatedClock final : public ev3plotter::Scheduler::IClock {
public:
    using clock = ev3plotter::Scheduler::clock;

    using AdvanceCallback = std::function<void(clock::duration)>;

    void on_advance(AdvanceCallback callback) { on_advance_ = std::move(callback); }

    clock::time_point now() const override { return current_; }

    void sleep_until(clock::time_point deadline) override {
        if (deadline > current_) {
            const auto elapsed{deadline - current_};
            current_ = deadline;
            if (on_advance_) {
                on_advance_(elapsed);
            }
        }
    }

private:
    clock::time_point current_{};
    AdvanceCallback on_advance_{};
};
} // namespace test_support
