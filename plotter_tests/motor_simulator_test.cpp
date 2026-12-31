#include "mock_motor.h"
#include <catch2/catch.hpp>
#include <limits>

using namespace std::chrono_literals;

namespace {
using test_support::MotorFixture;

struct SimulatorFixture : MotorFixture {
public:
    void advance(test_support::SimulatedClock::clock::duration elapsed) {
        time.sleep_until(time.now() + elapsed);
        sys.check_callbacks();
    }

    ev3dev::large_motor x{ev3dev::OUTPUT_B, sys};
    ev3dev::large_motor y{ev3dev::OUTPUT_C, sys};
};
} // namespace

TEST_CASE("Motor model accumulates fractional counts and clamps at the target", "[simulator][motor][model]") {
    test_support::MotorModel motor{0, 1050};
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

TEST_CASE_METHOD(SimulatorFixture, "Absolute speed changes require reissuing the command", "[simulator][motor][absolute]") {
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

TEST_CASE_METHOD(SimulatorFixture, "Regulated speed is latched and direct duty changes live", "[simulator][motor]") {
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

TEST_CASE_METHOD(SimulatorFixture, "Mechanical limits stall the motor until it reverses", "[simulator][motor][limits]") {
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

TEST_CASE_METHOD(SimulatorFixture, "Speed factors change measured speed without replacing a command", "[simulator][motor][disturbance]") {
    x.set_speed_sp(-600).run_forever();
    y.set_duty_cycle_sp(20).run_direct();
    x_motor.set_speed_factor(0.5);
    advance(1s);
    CHECK(x.position() == -300);
    CHECK(x.speed_sp() == -600);
    CHECK(x.speed() == -300);
    CHECK(y.position() == 210);

    x_motor.set_speed_factor(0.0);
    y_motor.set_speed_factor(0.5);
    advance(1s);
    CHECK(x.position() == -300);
    CHECK(x.speed() == 0);
    CHECK(y.position() == 315);

    x_motor.set_speed_factor(2.0);
    CHECK(x.speed() == -x.max_speed());
    x_motor.set_speed_factor(1.0);
    advance(1s);
    CHECK(x.position() == -900);
    CHECK(x.speed() == -600);
}

TEST_CASE("Motor model rejects invalid speed factors", "[simulator][motor][disturbance]") {
    test_support::MotorModel motor{0, 1050};
    REQUIRE_THROWS_AS(motor.set_speed_factor(-1.0), std::invalid_argument);
    REQUIRE_THROWS_AS(motor.set_speed_factor(std::numeric_limits<double>::infinity()), std::invalid_argument);
    REQUIRE_THROWS_AS(motor.set_speed_factor(std::numeric_limits<double>::quiet_NaN()), std::invalid_argument);
}

TEST_CASE_METHOD(MotorFixture, "Direct drive callbacks receive independent signed duty cycles", "[simulator][motor]") {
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
