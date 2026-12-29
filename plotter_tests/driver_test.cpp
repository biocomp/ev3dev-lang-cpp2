#include <catch2/catch.hpp>
#include <driver.h>
#include <scheduler.h>
#include <sstream>
#include <string>
#include <unordered_map>
#include <algorithm>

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

struct MockSystem : ev3dev::ISystem {
private:
    struct FileData {
        FileData(std::string initial_contents) : read{initial_contents} {}
        std::istringstream read;
        std::ostringstream write;
    };

public:
    class MockMotor {
    public:
        MockMotor(std::unordered_map<std::string, FileData&> attributes) : attributes_{std::move(attributes)} {}

        auto get(const std::string& attribute) const noexcept -> decltype(auto) {
            return attributes_.at(attribute).write.str();
        }

        void set(const std::string& attribute, const std::string& value) noexcept {
            attributes_.at(attribute).read = std::istringstream{value};
        }
    private:
        std::unordered_map<std::string, FileData&> attributes_;
    };

    struct MockOstream : ev3dev::file_ostream {
        MockOstream(std::ostream& stream)
            : is_open_{true},
            stream_{stream} {}
        MockOstream()
            : is_open_{false} {}

        bool is_open() const override { return true; }
        void close() override {}
        void clear() override {}
        void prepare(const std::string&) override {}

        std::ostream& get() override { return stream_; }
        const std::ostream& get() const override { return stream_; }

      private:
        std::ostringstream defaultStream_;
        bool is_open_;
        std::ostream& stream_{defaultStream_};
    };

    struct MockIstream : ev3dev::file_istream {
        MockIstream(std::istream& stream)
            : is_open_{true}
            , stream_{stream} {}
        MockIstream()
            : is_open_{false} {}

        bool is_open() const override { return true; }
        void close() override {}
        void clear() override {}

        void prepare(const std::string&) override {
            stream_.clear(); // clear the `failbit` and `eofbit`
            stream_.seekg(0);
        }

        std::istream& get() override { return stream_; }
        const std::istream& get() const override { return stream_; }

      private:
        std::istringstream defaultStream_;
        bool is_open_;
        std::istream& stream_{defaultStream_};
    };

    ev3dev::file_ostream& OpenForWrite(const std::string& path) const override {
        auto found = files_.find(path);
        auto it = found == files_.end() ? outputs_.try_emplace(path).first
                                        : outputs_.try_emplace(path, found->second.write).first;
        it->second.prepare(path);
        return it->second;
    }

    ev3dev::file_istream& OpenForRead(const std::string& path) const override {
        auto found = files_.find(path);
        auto it = found == files_.end() ? inputs_.try_emplace(path).first
                                        : inputs_.try_emplace(path, found->second.read).first;
        it->second.prepare(path);
        return it->second;
    }

    void System(const char*) const override {
        INFO("Should not be called!");
        REQUIRE(false);
    }

    const std::string& get_sys_root() const override { return sys_root_; }

    void ListFiles(ev3dev::zstring_ref dir, const std::function<bool(ev3dev::zstring_ref)>& fileFound) const override {
        auto foundDir = dirs_.find(std::string{dir.c_str(), dir.size()});
        if (foundDir != dirs_.end()) {
            for (auto&& f : foundDir->second) {
                if (! fileFound(f)) {
                    break;
                }
            }
        }
    }

    void add_motor(
        int index,
        std::string address,
        std::string driver_name,
        std::initializer_list<std::pair<std::string, std::string>> otherAttributesAndValues) {
        dirs_[sys_root_ + "/tacho-motor/"].push_back("motor" + std::to_string(index));

        std::unordered_map<std::string, FileData&> attributes;
        const auto file_root = sys_root_ + "/tacho-motor/motor" + std::to_string(index) + "/";

        const auto add_attribute{[&](auto&& name, auto&& value) {
            const auto& file = files_.emplace(file_root + name, value).first;
            attributes.emplace(name, file->second);
        }};

        add_attribute("address", address);
        add_attribute("driver_name", driver_name);

        for (auto&& a : otherAttributesAndValues) {
            add_attribute(a.first, a.second);
        }

        motors_[index].emplace(attributes);
    }

    MockMotor& get_motor(int index) { return *motors_[index]; }

  private:
    mutable std::unordered_map<std::string, FileData> files_;
    mutable std::unordered_map<std::string, MockIstream> inputs_;
    mutable std::unordered_map<std::string, MockOstream> outputs_;
    std::unordered_map<std::string, std::vector<std::string>> dirs_;
    std::string sys_root_{"/some/sys/root"};
    std::optional<MockMotor> motors_[3];
};

struct MotorFixture {
    static constexpr int tool_motor{0};
    static constexpr int x_motor{1};
    static constexpr int y_motor{2};
    MockSystem sys{};

    explicit MotorFixture(int position = 0) {
        const std::initializer_list<std::pair<std::string, std::string>> attributes{
            {"command", ""}, {"position", std::to_string(position)}, {"state", "stopped"}};
        sys.add_motor(tool_motor, "ev3-ports:outA", ev3dev::motor::motor_medium, attributes);
        sys.add_motor(x_motor, "ev3-ports:outB", ev3dev::motor::motor_large, attributes);
        sys.add_motor(y_motor, "ev3-ports:outC", ev3dev::motor::motor_large, attributes);
    }
};

struct PositionedFixture : MotorFixture {
    Scheduler scheduler{};
    state machine{scheduler, sys};

    PositionedFixture() : MotorFixture{42} {
        machine.gcode_state_.relative_moves = false;
        machine.gcode_state_.use_mm = true;
        auto& limits{machine.homed_.emplace()};
        limits.x_min = limits.y_min = raw_pos{0};
        limits.x_max = limits.y_max = raw_pos{1000};
    }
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
            {std::nullopt, 10, 0, 200}
        }))};
    CAPTURE(x, y);
    const auto speeds{pos::calc_speeds(machine, x, y)};
    CHECK(speeds.x == expectedX);
    CHECK(speeds.y == expectedY);
}

TEST_CASE_METHOD(MotorFixture, "Identical motor paths in different systems have independent streams", "[driver][streams]") {
    MotorFixture other{73};
    ev3dev::large_motor first{ev3dev::OUTPUT_B, sys};
    ev3dev::large_motor second{ev3dev::OUTPUT_B, other.sys};
    sys.get_motor(x_motor).set("position", "42");
    CHECK(first.position() == 42);
    CHECK(second.position() == 73);
    first.reset();
    second.stop();
    CHECK(sys.get_motor(x_motor).get("command") == "reset");
    CHECK(other.sys.get_motor(x_motor).get("command") == "stop");
}

TEST_CASE_METHOD(MotorFixture, "home() will run all motors till they stall and report stalled values", "[driver][homing]") {
    state* statePtr{nullptr};

    int step{0};
    auto mock{[&] {
        CAPTURE(step);
        switch (step) {
        case 0:
            REQUIRE(sys.get_motor(tool_motor).get("command") == "resetrun-direct");
            sys.get_motor(tool_motor).set("position", "-30");
            sys.get_motor(tool_motor).set("state", "running stalled");
            break;

        case 1:
            sys.get_motor(tool_motor).set("state", "stopped");

            REQUIRE(sys.get_motor(x_motor).get("command") == "resetrun-direct");
            sys.get_motor(x_motor).set("position", "60");
            sys.get_motor(x_motor).set("state", "running stalled");
            break;

        case 2:
            sys.get_motor(x_motor).set("state", "stopped");

            REQUIRE(sys.get_motor(x_motor).get("command") == "resetrun-directstoprun-direct");
            sys.get_motor(x_motor).set("position", "-60");
            sys.get_motor(x_motor).set("state", "running stalled");
            break;

        case 3:
            sys.get_motor(x_motor).set("state", "stopped");

            REQUIRE(sys.get_motor(y_motor).get("command") == "resetrun-direct");
            sys.get_motor(y_motor).set("position", "-1000");
            sys.get_motor(y_motor).set("state", "running stalled");
            break;

        case 4:
            sys.get_motor(y_motor).set("state", "stopped");

            REQUIRE(sys.get_motor(y_motor).get("command") == "resetrun-directstoprun-direct");
            sys.get_motor(y_motor).set("position", "1000");
            sys.get_motor(y_motor).set("state", "running stalled");
            break;

        case 5:
            // Supposed to be going for better tool down homing position. But doesn't yet.
            break;

        case 6:
            sys.get_motor(y_motor).set("state", "stopped");

            REQUIRE(sys.get_motor(tool_motor).get("command") == "resetrun-directstoprun-direct");
            sys.get_motor(tool_motor).set("position", "40");
            sys.get_motor(tool_motor).set("state", "running stalled");
            break;

        case 7: // Next step will show the dialog, and this one does nothing.
            break;

        case 8:
            statePtr->widget_->handle_event(ev3plotter::event::ok);
            break;

        default:
            break;
        }

        ++step;
    }};

    Scheduler scheduler{mock};

    state s{scheduler, sys};
    statePtr = &s;
    MockWidget widget;
    bool done{false};

    homing_results results;
    commands::home(s, scheduler, widget, [&](auto&& r) {
        REQUIRE(r.index() == 0);
        done = true;
        results = std::get<0>(r);
    });

    scheduler.run();

    REQUIRE(done);
    CHECK(results.x_min.get() == 30);
    CHECK(results.x_max.get() == -30);
    CHECK(results.y_min.get() == -650);
    CHECK(results.y_max.get() == 970);
    CHECK(results.tool_up_pos.get() == -10);
    CHECK(results.tool_down_pos.get() == 25);
}
