#include <catch2/catch.hpp>
#include <driver.h>
#include "mock_motor.h"
#include <string>
#include <array>
#include <cstdint>

using namespace ev3plotter;

namespace {
struct MockWidget : IWidget {
    struct MockState : public widget_state {
        bool changed() noexcept {
            REQUIRE(false);
            return false; /* Should not be called */
        }
        bool handle_event(event) noexcept {
            REQUIRE(false);
            return false; /* Should not be called */
        }
        void draw(display&) const noexcept { REQUIRE(false); /* Should not be called */ }
    };

    std::unique_ptr<widget_state> make() const noexcept { return std::make_unique<MockState>(); }
};

using test_support::MockSystem;
using test_support::MockMotor;
using test_support::MotorFixture;

struct PositionedFixture : MotorFixture {
public:
    PositionedFixture() : MotorFixture{start_steps} {
        machine.gcode_state_.relative_moves = false;
        machine.gcode_state_.use_mm = true;
        auto& limits{machine.homed_.emplace()};
        limits.x_min = limits.y_min = raw_pos{0};
        limits.x_max = limits.y_max = raw_pos{1000};
    }

    static constexpr int start_steps{42};
    Scheduler scheduler{};
    state machine{scheduler, sys};
};

using Coordinate = std::optional<double>;
} // namespace

TEST_CASE("calculate_speeds() for relative moves", "[driver][speed][relative]") {
    Scheduler scheduler{};
    MockSystem sys{};
    state machine{scheduler, sys};
    machine.gcode_state_.relative_moves = true;
    machine.gcode_state_.use_mm = true;

    const auto [x, y, expectedX, expectedY]{GENERATE(
        table<Coordinate, Coordinate, int, int>({
            {std::nullopt, std::nullopt, 0, 0},
            {123, std::nullopt, 200, 0},
            {-123, std::nullopt, 200, 0},
            {std::nullopt, 123, 0, 200},
            {std::nullopt, -123, 0, 200},
            {42 * GCodeState::c_stepsToMm[0], 42 * GCodeState::c_stepsToMm[1], 141, 141},
            {42 * GCodeState::c_stepsToMm[0], -42 * GCodeState::c_stepsToMm[1], 141, 141},
            {-42 * GCodeState::c_stepsToMm[0], -42 * GCodeState::c_stepsToMm[1], 141, 141},
            {42 * GCodeState::c_stepsToMm[0], -7 * GCodeState::c_stepsToMm[1], 33, 5}
        }))};
    CAPTURE(x, y);
    const auto speeds{pos::calc_speeds(machine, x, y)};
    CHECK(speeds.x == expectedX);
    CHECK(speeds.y == expectedY);
}

TEST_CASE_METHOD(PositionedFixture, "calculate_speeds() for absolute moves", "[driver][speed][absolute]") {
    const auto [x, y, expectedX, expectedY]{GENERATE(
        table<Coordinate, Coordinate, int, int>({
            {std::nullopt, std::nullopt, 0, 0},
            {10, std::nullopt, 200, 0},
            {1, std::nullopt, 200, 0},
            {std::nullopt, 1, 0, 200},
            {std::nullopt, 10, 0, 200},
            {123, std::nullopt, 200, 0},
            {-123, std::nullopt, 200, 0},
            {std::nullopt, 123, 0, 200},
            {std::nullopt, -123, 0, 200},
            {start_steps * GCodeState::c_stepsToMm[0], std::nullopt, 0, 0},
            {std::nullopt, start_steps * GCodeState::c_stepsToMm[1], 0, 0}
        }))};
    CAPTURE(x, y);
    const auto speeds{pos::calc_speeds(machine, x, y)};
    CHECK(speeds.x == expectedX);
    CHECK(speeds.y == expectedY);
}

TEST_CASE_METHOD(PositionedFixture, "Absolute speeds use displacement from the current position", "[driver][speed][absolute]") {
    const auto dx{GENERATE(-42, 0, 42)};
    const auto dy{GENERATE(-42, 0, 42)};
    CAPTURE(dx, dy);

    const auto x{(start_steps + dx) * GCodeState::c_stepsToMm[0]};
    const auto y{(start_steps + dy) * GCodeState::c_stepsToMm[1]};
    const auto speeds{pos::calc_speeds(machine, x, y)};

    if (dx != 0 && dy != 0) {
        CHECK(speeds.x == 141);
        CHECK(speeds.y == 141);
    } else {
        CHECK(speeds.x == (dx == 0 ? 0 : 200));
        CHECK(speeds.y == (dy == 0 ? 0 : 200));
    }
}

TEST_CASE_METHOD(PositionedFixture, "A 6-to-1 absolute move preserves the axis speed ratio", "[driver][speed][absolute]") {
    const auto x{(start_steps + 42) * GCodeState::c_stepsToMm[0]};
    const auto y{(start_steps - 7) * GCodeState::c_stepsToMm[1]};
    const auto speeds{pos::calc_speeds(machine, x, y)};

    REQUIRE(speeds.y > 0);

    // Allow half a speed unit of rounding on each axis, expressed in X units.
    CHECK(std::abs(speeds.x - 6 * speeds.y) <= 3);
}

TEST_CASE_METHOD(MotorFixture, "Identical motor paths in different systems have independent streams", "[driver][streams]") {
    MotorFixture other{73};
    ev3dev::large_motor first{ev3dev::OUTPUT_B, sys};
    ev3dev::large_motor second{ev3dev::OUTPUT_B, other.sys};
    x_motor.set_position(42);
    CHECK(first.position() == 42);
    CHECK(second.position() == 73);
    std::string first_command{};
    std::string second_command{};
    x_motor.on_command([&](const auto& value) { first_command = value; });
    other.x_motor.on_command([&](const auto& value) { second_command = value; });
    first.reset();
    second.stop();
    sys.check_callbacks();
    other.sys.check_callbacks();
    CHECK(first_command == "reset");
    CHECK(second_command == "stop");
}

TEST_CASE_METHOD(MotorFixture, "Direct drive callbacks receive independent signed duty cycles", "[driver][motor]") {
    ev3dev::large_motor x{ev3dev::OUTPUT_B, sys};
    ev3dev::large_motor y{ev3dev::OUTPUT_C, sys};
    std::vector<int> duties{};
    x_motor.on_run_direct([&](int duty) {
        duties.push_back(duty);
        x_motor.stall_at(17);
    });
    y_motor.set_mechanical_limits(-80, 90);

    x.set_duty_cycle_sp(-37);
    y.set_duty_cycle_sp(22);
    y.run_direct();
    time.sleep_until(time.now() + std::chrono::seconds{1});
    x.run_direct();
    x.stop();
    x.set_duty_cycle_sp(45).run_direct();
    sys.check_callbacks();

    CHECK(duties == std::vector<int>{-37, 45});
    CHECK(x.position() == 17);
    CHECK(y.position() == 90);
    CHECK(x.state().count("stalled") == 1);
    x.stop();
    CHECK(x.state().count("stalled") == 0);
    CHECK(y.state().count("stalled") == 1);
}

namespace {
struct HomingFixture : MotorFixture {
public:
    void run_homing() {
        const std::array<MockMotor*, 3> motors{&tool_motor, &x_motor, &y_motor};
        for (std::size_t i{0}; i < motors.size(); ++i) {
            motors[i]->on_command([this, i](const auto& command) { commands_by_motor[i].push_back(command); });
        }

        commands::home(machine, scheduler, previous, [this](const auto& result) {
            REQUIRE(result.index() == 0);
            results = std::get<0>(result);
        });
        REQUIRE(machine.widget_);
        progress_dialog = reinterpret_cast<std::uintptr_t>(machine.widget_.get());
        const auto start{time.now()};
        scheduler.run();

        // Six motor starts, plus the scheduler's polling intervals.
        CHECK(time.now() - start >= 6 * std::chrono::milliseconds{300});
        REQUIRE(accepted);
        REQUIRE(results);

        const std::vector<std::string> expected{"reset", "run-direct", "stop", "run-direct", "stop"};
        for (std::size_t i{0}; i < motors.size(); ++i) {
            motors[i]->on_command({});
            CAPTURE(i);
            CHECK(commands_by_motor[i] == expected);
        }
    }

    std::optional<homing_results> results{};

private:
    void after_step() {
        sys.check_callbacks();
        if (++callbacks > 2000 || time.now().time_since_epoch() > std::chrono::seconds{15}) {
            FAIL("Homing exceeded its simulation budget");
        }

        if (! accepted && reinterpret_cast<std::uintptr_t>(machine.widget_.get()) != progress_dialog) {
            REQUIRE(machine.widget_);
            accepted = true;
            machine.widget_->handle_event(event::ok);
        }
    }

    Scheduler scheduler{time, [this] { after_step(); }};
    state machine{scheduler, sys};
    MockWidget previous{};
    std::array<std::vector<std::string>, 3> commands_by_motor{};
    std::uintptr_t progress_dialog{};
    bool accepted{false};
    int callbacks{0};
};
} // namespace

TEST_CASE_METHOD(HomingFixture, "home() will run all motors till they stall and report stalled values", "[driver][homing]") {
    tool_motor.set_mechanical_limits(-30, 40);
    x_motor.set_mechanical_limits(-60, 60);
    y_motor.set_mechanical_limits(-1000, 1000);

    run_homing();

    CHECK(results->x_min.get() == 30);
    CHECK(results->x_max.get() == -30);
    CHECK(results->y_min.get() == -650);
    CHECK(results->y_max.get() == 970);
    CHECK(results->tool_up_pos.get() == -10);
    CHECK(results->tool_down_pos.get() == 25);
}

TEST_CASE_METHOD(MotorFixture, "Stop interrupts homing during motor startup", "[driver][homing][timing]") {
    using namespace std::chrono_literals;
    int callbacks{};
    Scheduler scheduler{time, [&] {
        if (++callbacks > 100) {
            FAIL("Homing did not terminate after Stop");
        }
    }};
    state machine{scheduler, sys};
    machine.homed_.emplace();
    MockWidget previous{};
    std::optional<std::string> error{};
    const auto start{scheduler.now()};
    commands::home(machine, scheduler, previous, [&](const auto& result) {
        REQUIRE(result.index() == 1);
        error = std::get<1>(result);
    });

    scheduler.schedule(100ms, [&] {
        CHECK(scheduler.now() - start == 100ms);
        CHECK(machine.tool_motor.state().count("running") == 1);
        REQUIRE(machine.widget_);
        machine.widget_->handle_event(event::ok);
        CHECK(machine.tool_motor.state().count("stopped") == 1);
    });

    scheduler.run();
    sys.check_callbacks();
    REQUIRE(error);
    CHECK(*error == "Homing cancelled");
    CHECK_FALSE(machine.homed_);
}
