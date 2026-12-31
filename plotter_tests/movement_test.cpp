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

TEST_CASE_METHOD(MovementFixture, "Diagonal movement compensates for a slower Y motor", "[movement][disturbance]") {
    const auto sign{GENERATE(-1, 1)};
    CAPTURE(sign);
    int peak_gap{};
    check_position = [&](int px, int py) {
        peak_gap = std::max(peak_gap, std::abs(px - py));
    };

    SECTION("Y runs at 80 percent throughout") {
        y_motor.set_speed_factor(0.8);
    }

    SECTION("Y loses half its speed for 400 ms") {
        scheduler.schedule(200ms, [&] { y_motor.set_speed_factor(0.5); });
        scheduler.schedule(600ms, [&] { y_motor.set_speed_factor(1.0); });
    }

    const raw_pos target{100 * sign};
    bool completed{};
    commands::go(machine, scheduler, target, target, {}, 100, 100, [&] { completed = true; });

    scheduler.run();
    CHECK(completed);
    CHECK(peak_gap <= 2);
    CHECK(x.position() == 100 * sign);
    CHECK(y.position() == 100 * sign);
}
