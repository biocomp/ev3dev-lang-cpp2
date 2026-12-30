#pragma once

#include <scheduler.h>

namespace test_support {
class SimulatedClock final : public ev3plotter::Scheduler::IClock {
public:
    using clock = ev3plotter::Scheduler::clock;

    clock::time_point now() const override { return current_; }

    void sleep_until(clock::time_point deadline) override {
        if (deadline > current_) {
            current_ = deadline;
        }
    }

private:
    clock::time_point current_{};
};
} // namespace test_support
