#pragma once

#include "motor_model.h"
#include "simulated_clock.h"
#include <tests/mock_filesystem.h>
#include <array>
#include <stdexcept>

namespace test_support {
struct MockSystem : test_support::MockFileSystem {
public:
    void System(const char*) const override { throw std::logic_error{"Unexpected system command"}; }

    using MockFileSystem::set_file_value;

    std::string add_motor(std::size_t index, const std::string& address, const std::string& driver) {
        const auto path{add_device_directory("tacho-motor", "motor" + std::to_string(index))};
        set_file_value(path + "address", address);
        set_file_value(path + "driver_name", driver);
        return path;
    }
};

class MockMotor {
public:
    using RunDirectCallback = std::function<void(int)>;

    MockMotor(MockSystem& sys, std::size_t index, const std::string& address, const std::string& driver, int position)
        : sys_{sys}, path_{sys.add_motor(index, address, driver)},
          model_{position, driver == ev3dev::motor::motor_medium ? 1560 : 1050} {
        sys_.set_file_value(path_ + "max_speed", std::to_string(model_.max_speed()));
        publish_settings();
        publish_motion();
        for (const auto& name : attributes_) {
            sys_.on_write(path_ + name, [this, name](const auto& value) { write(name, value); });
        }
    }

    MockMotor(const MockMotor&) = delete;
    MockMotor& operator=(const MockMotor&) = delete;

    ~MockMotor() {
        for (const auto& name : attributes_) {
            sys_.on_write(path_ + name, {});
        }
    }

    void on_run_direct(RunDirectCallback callback) { run_direct_ = std::move(callback); }
    void on_command(MockSystem::WriteCallback observer) { observer_ = std::move(observer); }
    void set_mechanical_limits(int min, int max) { model_.set_limits(min, max); }

    void set_speed_factor(double factor) {
        model_.set_speed_factor(factor);
        publish_motion();
    }

    void set_position(int position) {
        model_.set_position(position);
        publish_motion();
    }

    void stall_at(int position) {
        model_.stall_at(position);
        publish_motion();
    }

    void advance(SimulatedClock::clock::duration elapsed) {
        model_.advance(elapsed);
        publish_motion();
    }

private:
    struct Settings {
    public:
        int speed{};
        int target{};
        int duty{};
        std::string stop_action{"coast"};
    };

    void publish_motion() {
        sys_.set_file_value(path_ + "position", std::to_string(model_.position()));
        sys_.set_file_value(path_ + "speed", std::to_string(model_.speed()));
        sys_.set_file_value(path_ + "state", model_.state());
    }

    void publish_settings() {
        sys_.set_file_value(path_ + "speed_sp", std::to_string(pending_.speed));
        sys_.set_file_value(path_ + "position_sp", std::to_string(pending_.target));
        sys_.set_file_value(path_ + "duty_cycle_sp", std::to_string(pending_.duty));
        sys_.set_file_value(path_ + "stop_action", pending_.stop_action);
    }

    void apply_duty() {
        model_.run_direct(pending_.duty);
        if (run_direct_) {
            run_direct_(pending_.duty);
        }
    }

    void write(const std::string& name, const std::string& value) {
        if (name == "command") {
            handle_command(value);
        } else if (name == "position") {
            model_.set_position(std::stoi(value));
        } else if (name == "stop_action") {
            if (value != "hold" && value != "brake" && value != "coast") {
                throw std::invalid_argument{"Invalid stop action"};
            }

            pending_.stop_action = value;
        } else if (name == "position_sp") {
            pending_.target = std::stoi(value);
        } else if (name == "speed_sp") {
            pending_.speed = checked_value(value, model_.max_speed());
        } else if (name == "duty_cycle_sp") {
            pending_.duty = checked_value(value, 100);

            // Only direct mode applies a setpoint write without a new command.
            if (model_.mode() == MotorModel::Mode::direct) {
                apply_duty();
            }
        }

        publish_settings();
        publish_motion();
    }

    static int checked_value(const std::string& value, int limit) {
        const auto number{std::stoi(value)};
        if (number < -limit || number > limit) {
            throw std::out_of_range{"Motor setpoint exceeds limit"};
        }

        return number;
    }

    void handle_command(const std::string& command) {
        if (observer_) {
            observer_(command);
        }

        // The model owns the active motion. Later writes only change pending settings.
        if (command == "reset") {
            pending_ = Settings{};
            model_.stop(false);
            model_.set_position(0);
        } else if (command == "stop") {
            model_.stop(pending_.stop_action == "hold");
        } else if (command == "run-direct") {
            apply_duty();
        } else if (command == "run-forever") {
            model_.run_forever(pending_.speed);
        } else if (command == "run-to-abs-pos") {
            model_.run_to(pending_.target, pending_.speed, pending_.stop_action == "hold");
        } else {
            throw std::runtime_error{"Unsupported mock motor command: " + command};
        }
    }

    inline static const std::array<std::string, 6> attributes_{
        "command", "position", "speed_sp", "position_sp", "duty_cycle_sp", "stop_action"};
    MockSystem& sys_;
    const std::string path_;
    MotorModel model_;
    Settings pending_{};
    RunDirectCallback run_direct_{};
    MockSystem::WriteCallback observer_{};
};

struct MotorFixture {
public:
    explicit MotorFixture(int position = 0)
        : tool_motor{sys, 0, "ev3-ports:outA", ev3dev::motor::motor_medium, position},
          x_motor{sys, 1, "ev3-ports:outB", ev3dev::motor::motor_large, position},
          y_motor{sys, 2, "ev3-ports:outC", ev3dev::motor::motor_large, position} {
        time.on_advance([this](auto elapsed) {
            tool_motor.advance(elapsed);
            x_motor.advance(elapsed);
            y_motor.advance(elapsed);
        });
    }

    MockSystem sys{};
    MockMotor tool_motor;
    MockMotor x_motor;
    MockMotor y_motor;
    SimulatedClock time{};
};

} // namespace test_support
