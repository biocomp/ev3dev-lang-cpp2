#include "mock_motor.h"
#include <algorithm>
#include <functional>
#include <catch2/catch.hpp>
#include <driver.h>

using namespace ev3plotter;
using namespace std::chrono_literals;

namespace {
struct MovementFixture : test_support::MotorFixture {
public:
    void advance(Scheduler::clock::duration elapsed) {
        time.sleep_until(time.now() + elapsed);
        sys.check_callbacks();
    }

    std::function<void(int, int)> check_position{};
    Scheduler scheduler{time, [this] {
        sys.check_callbacks();
        if (check_position) {
            const auto px{x.position()};
            const auto py{y.position()};
            CAPTURE(px, py);
            check_position(px, py);
        }

        if (++steps > 2000 || time.now().time_since_epoch() > 15s) {
            FAIL("Movement did not finish within the simulation budget");
        }
    }};
    state machine{scheduler, sys};
    ev3dev::motor& x{machine.x_motor};
    ev3dev::motor& y{machine.y_motor};

private:
    int steps{};
};
} // namespace

TEST_CASE("Motor model accumulates fractional counts and clamps at the target", "[motor][model]") {
    test_support::MotorModel motor{0};
    motor.run_to(-3, 1, true);
    for (int i{0}; i < 100; ++i) {
        motor.advance(10ms);
    }

    CHECK(motor.position() == -1);
    CHECK(motor.speed() == -1);
    motor.advance(1h);
    CHECK(motor.position() == -3);
    CHECK(motor.speed() == 0);
    CHECK(motor.mode() == test_support::MotorModel::Mode::holding);
}

TEST_CASE_METHOD(MovementFixture, "Absolute speed changes require reissuing the command", "[motor][absolute]") {
    x.set_stop_action("hold").set_position_sp(100).set_speed_sp(100).run_to_abs_pos();
    advance(200ms);
    CHECK(x.position() == 20);
    x.set_speed_sp(200);
    advance(200ms);
    CHECK(x.speed_sp() == 200);
    CHECK(x.speed() == 100);
    CHECK(x.position() == 40);

    x.run_to_abs_pos();
    CHECK(x.position() == 40);
    CHECK(x.position_sp() == 100);
    advance(200ms);
    CHECK(x.position() == 80);
    CHECK(x.speed() == 200);

    // Pending changes must not affect the current target or its stop action.
    x.set_position_sp(-50).set_stop_action("brake");
    advance(100ms);
    CHECK(x.position() == 100);
    CHECK(x.state().count("holding") == 1);
    x.run_to_abs_pos();
    CHECK(x.speed() == -200);
    advance(1s);
    CHECK(x.position() == -50);
    CHECK(x.speed() == 0);
    CHECK(x.state().count("holding") == 0);
}

TEST_CASE_METHOD(MovementFixture, "Regulated speed is latched and direct duty changes live", "[motor]") {
    x.set_speed_sp(100).run_forever();
    y.set_duty_cycle_sp(20).run_direct();
    advance(1s);
    CHECK(x.position() == 100);
    CHECK(y.position() == 210);

    x.set_speed_sp(-50);
    y.set_duty_cycle_sp(-40);
    advance(500ms);
    CHECK(x.position() == 150);
    CHECK(y.position() == 0);

    x.run_forever();
    y.stop();
    advance(1s);
    CHECK(x.position() == 100);
    CHECK(y.position() == 0);
    x.reset();
    advance(1s);
    CHECK(x.position() == 0);
    CHECK(x.speed_sp() == 0);
    CHECK(x.speed() == 0);
}

TEST_CASE_METHOD(MovementFixture, "Mechanical limits stall the motor until it reverses", "[motor][limits]") {
    x_motor.set_mechanical_limits(-30, 50);
    x.set_position_sp(80).set_speed_sp(100).run_to_abs_pos();
    advance(200ms);
    CHECK(x.position() == 20);
    CHECK(x.state().count("stalled") == 0);
    advance(1s);
    CHECK(x.position() == 50);
    CHECK(x.state().count("stalled") == 1);
    CHECK(x.speed() == 0);

    x.set_position_sp(-10).run_to_abs_pos();
    advance(100ms);
    CHECK(x.position() == 40);
    CHECK(x.state().count("stalled") == 0);
}

TEST_CASE_METHOD(MovementFixture, "Plotter moves three axes on one clock and completes once", "[driver][movement]") {
    const auto sign{GENERATE(-1, 1)};
    CAPTURE(sign);
    int completed{};
    commands::go(machine, scheduler, raw_pos{200 * sign}, raw_pos{-100 * sign}, raw_pos{40}, 200, 100,
        [&] { ++completed; });

    scheduler.schedule(500ms, [&] {
        CHECK(completed == 0);
        CHECK(x.position() == 100 * sign);
        CHECK(y.position() == -50 * sign);
        CHECK(machine.tool_motor.position() == 40);
        CHECK(machine.tool_motor.state().count("holding") == 1);
    });

    check_position = [](int px, int py) { CHECK(px == -2 * py); };
    scheduler.run();
    CHECK(completed == 1);
    CHECK(x.position() == 200 * sign);
    CHECK(y.position() == -100 * sign);
    CHECK(x.state().count("holding") == 1);
    CHECK(y.state().count("holding") == 1);
    CHECK(scheduler.now().time_since_epoch() == 1s);
}

TEST_CASE_METHOD(MovementFixture, "Plotter waits for the slower axis and leaves omitted axes alone", "[driver][movement]") {
    tool_motor.set_position(17);
    bool completed{};
    commands::go(machine, scheduler, raw_pos{20}, raw_pos{100}, {}, 100, 100, [&] { completed = true; });
    scheduler.schedule(500ms, [&] {
        CHECK_FALSE(completed);
        CHECK(x.position() == 20);
        CHECK(y.position() == 50);
    });

    scheduler.run();
    CHECK(completed);
    CHECK(y.position() == 100);
    CHECK(machine.tool_motor.position() == 17);
    CHECK(scheduler.now().time_since_epoch() == 1s);
}

TEST_CASE_METHOD(MovementFixture, "Calculated diagonal speeds drive both axes into hold", "[driver][movement]") {
    machine.gcode_state_.relative_moves = true;
    machine.gcode_state_.use_mm = true;
    const auto speeds{pos::calc_speeds(machine, 100 * GCodeState::c_stepsToMm[0], 100 * GCodeState::c_stepsToMm[1])};
    bool completed{};
    commands::go(machine, scheduler, raw_pos{100}, raw_pos{100}, {}, speeds.x, speeds.y, [&] {
        completed = true;
        CHECK(x.state().count("holding") == 1);
        CHECK(y.state().count("holding") == 1);
    });

    scheduler.schedule(500ms, [&] {
        CHECK_FALSE(completed);
        CHECK(x.position() == y.position());
        CHECK(x.position() > 0);
    });

    check_position = [](int px, int py) { CHECK(px == py); };
    scheduler.run();
    REQUIRE(completed);
    CHECK(x.position() == 100);
    CHECK(y.position() == 100);
}

TEST_CASE_METHOD(MovementFixture, "Diagonal movement follows a line from an offset start", "[movement]") {
    x_motor.set_position(10);
    y_motor.set_position(20);
    check_position = [](int px, int py) { CHECK(px - 10 == 2 * (py - 20)); };

    commands::go(machine, scheduler, raw_pos{210}, raw_pos{120}, {}, 200, 100, nullptr);
    scheduler.run();
    CHECK(x.position() == 210);
    CHECK(y.position() == 120);
}

TEST_CASE_METHOD(MovementFixture, "Tool movement leaves both carriage axes stationary", "[movement]") {
    x_motor.set_position(2);
    y_motor.set_position(5);
    check_position = [](int px, int py) {
        CHECK(px == 2);
        CHECK(py == 5);
    };

    commands::go(machine, scheduler, {}, {}, raw_pos{40}, nullptr);
    scheduler.run();
    CHECK(machine.tool_motor.position() == 40);
}

TEST_CASE_METHOD(MovementFixture, "Early X arrival bends a diagonal despite an exact endpoint", "[movement]") {
    int max_gap{};
    check_position = [&](int px, int py) {
        const auto gap{px - py};
        CHECK(gap >= 0);
        CHECK(gap <= 50);
        max_gap = std::max(max_gap, gap);
    };

    commands::go(machine, scheduler, raw_pos{100}, raw_pos{100}, {}, 200, 100, nullptr);
    scheduler.run();

    // At 500 ms X reaches 100 while Y is only halfway there.
    CHECK(max_gap == 50);
    CHECK(x.position() == 100);
    CHECK(y.position() == 100);
}
