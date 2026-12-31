#pragma once

#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace test_support {

// Motor model, with speed in encoder counts per second. No inertia or PID transients.
class MotorModel {
public:
    enum class Mode { stopped, holding, direct, regulated, absolute };

    MotorModel(int position, int max_speed) : position_{static_cast<double>(position)}, max_speed_{max_speed} {
        if (max_speed <= 0) {
            throw std::invalid_argument{"Maximum speed must be positive"};
        }
    }

    int max_speed() const { return max_speed_; }

    // Model a disturbance without changing the command. Zero pauses motion until restored.
    void set_speed_factor(double factor) {
        if (! std::isfinite(factor) || factor < 0) {
            throw std::invalid_argument{"Speed factor must be finite and nonnegative"};
        }

        speed_factor_ = factor;
    }

    void set_limits(int low, int high) {
        if (low > high || position_ < low || position_ > high) {
            throw std::invalid_argument{"Invalid motor travel limits"};
        }

        low_ = low;
        high_ = high;
    }

    void set_position(int value) { position_ = value; }
    int position() const { return static_cast<int>(std::lround(position_)); }
    int speed() const { return static_cast<int>(std::lround(actual_velocity())); }
    Mode mode() const { return mode_; }

    const char* state() const {
        if (mode_ == Mode::holding) {
            return "holding";
        }

        if (mode_ == Mode::stopped) {
            return "stopped";
        }

        return stalled_ ? "running stalled" : "running";
    }

    void stop(bool hold) {
        mode_ = hold ? Mode::holding : Mode::stopped;
        requested_velocity_ = 0;
        stalled_ = false;
    }

    void stall_at(int value) {
        set_position(value);
        stalled_ = true;
    }

    void run_forever(int speed) {
        mode_ = Mode::regulated;
        requested_velocity_ = speed;
        stalled_ = false;
    }

    void run_direct(int duty) {
        mode_ = Mode::direct;

        // Approximate unloaded speed with a linear duty response.
        requested_velocity_ = static_cast<double>(max_speed_) * duty / 100.0;
        stalled_ = false;
    }

    void run_to(int target, int speed, bool hold) {
        target_ = target;
        hold_at_target_ = hold;
        mode_ = Mode::absolute;
        requested_velocity_ = std::copysign(static_cast<double>(speed), target_ - position_);
        stalled_ = false;
        if (position() == target) {
            position_ = target_;
            stop(hold_at_target_);
        }
    }

    void advance(std::chrono::duration<double> elapsed) {
        const auto velocity{actual_velocity()};
        if (velocity == 0 || elapsed.count() <= 0) {
            return;
        }

        const auto next{position_ + velocity * elapsed.count()};

        // The driver checks the encoder, so entering the target count also ends the move.
        const auto encoder{std::round(next)};
        if (mode_ == Mode::absolute && target_ >= low_ && target_ <= high_ &&
            (velocity > 0 ? encoder >= target_ : encoder <= target_)) {
            position_ = target_;
            stop(hold_at_target_);
            return;
        }

        position_ = std::clamp(next, low_, high_);
        stalled_ = position_ == low_ || position_ == high_;
    }

private:
    double actual_velocity() const {
        const auto limit{static_cast<double>(max_speed_)};
        return stalled_ ? 0.0 : std::clamp(requested_velocity_ * speed_factor_, -limit, limit);
    }

    double position_{};
    const int max_speed_;
    double speed_factor_{1.0};
    double requested_velocity_{};
    double low_{std::numeric_limits<int>::lowest()};
    double high_{std::numeric_limits<int>::max()};
    int target_{};
    Mode mode_{Mode::stopped};
    bool hold_at_target_{};
    bool stalled_{};
};
} // namespace test_support
