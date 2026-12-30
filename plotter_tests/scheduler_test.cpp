#include <catch2/catch.hpp>

#include "simulated_clock.h"

using namespace ev3plotter;

namespace {
struct SchedulerFixture {
public:
    test_support::SimulatedClock time{};
    Scheduler s{time};
};

struct Results : public std::string {
    auto Add(std::string val) {
        return [this, val] { append(val); };
    }
};
} // namespace

TEST_CASE_METHOD(SchedulerFixture, "Scheduling 3 operations", "[scheduler]") {
    Results results{};
    s.schedule([&] {
        results += "a";
        s.schedule(results.Add("c"));
    });
    s.schedule(results.Add("b"));

    REQUIRE(results == "");
    s.run();
    REQUIRE(results == "abc");
    results.clear();
    s.run();
    REQUIRE(results == "");
}

TEST_CASE_METHOD(SchedulerFixture, "Scheduling no operations", "[scheduler]") {
    s.run();
}

TEST_CASE_METHOD(SchedulerFixture, "Scheduling with time", "[scheduler][timing]") {
    Results results{};
    const auto start{time.now()};
    s.schedule(std::chrono::milliseconds{500}, [&] {
        CHECK(time.now() - start == std::chrono::milliseconds{500});
        results += "a";
    });
    s.schedule(results.Add("b"));

    s.run();
    REQUIRE(results == "ba");
}

TEST_CASE_METHOD(SchedulerFixture, "Scheduling with priority - smaller priority runs first", "[scheduler]") {
    Results results{};
    s.schedule(priority{3}, results.Add("d"));
    s.schedule(results.Add("a"));
    s.schedule(priority{2}, results.Add("c"));
    s.schedule(priority{0}, [&] {
        results += "a";
        s.schedule(priority{0}, results.Add("b"));
    });

    s.run();
    REQUIRE(results == "aabcd");
}

TEST_CASE_METHOD(SchedulerFixture, "Scheduling with time and priority, and from within callbacks", "[scheduler][timing]") {
    Results results{};
    s.schedule(priority{3}, results.Add("d"));
    s.schedule(priority{2}, [&] {
        results += "c";
        s.schedule(priority{0}, std::chrono::milliseconds{500}, results.Add("e"));
    });
    s.schedule(priority{0}, [&] {
        results += "a";
        s.schedule(priority{0}, results.Add("b"));
        s.schedule(priority{0}, std::chrono::milliseconds{1000}, results.Add("f"));
    });
    s.schedule(priority{0}, [&] {
        s.schedule(priority{0}, std::chrono::milliseconds{1500}, results.Add("g"));
    });

    s.run();
    REQUIRE(results == "abcdefg");
    CHECK(time.now().time_since_epoch() == std::chrono::milliseconds{1500});
}

TEST_CASE_METHOD(SchedulerFixture, "Self-scheduling can make an infinite loop", "[scheduler]") {
    Results results{};


    std::function<void()> loop{};
    int count{0};
    loop = [&] {
        if (count != 10) {
            results += std::to_string(count);
            s.schedule(priority{10}, loop);
            ++count;
        }
    };

    s.schedule(loop);
    s.run();

    REQUIRE(results == "0123456789");
}
TEST_CASE_METHOD(SchedulerFixture, "Equal deadlines respect priority and insertion order", "[scheduler][timing]") {
    using namespace std::chrono_literals;
    Results results{};
    s.schedule(priority{2}, 1h, results.Add("c"));
    s.schedule(priority{1}, 1h, results.Add("a"));
    s.schedule(priority{1}, 1h, results.Add("b"));

    s.run();
    CHECK(results == "abc");
    CHECK(time.now().time_since_epoch() == 1h);
}

TEST_CASE_METHOD(SchedulerFixture, "Overdue tasks run without moving time backwards", "[scheduler][timing]") {
    using namespace std::chrono_literals;
    Results results{};
    s.schedule(10ms, [&] {
        time.sleep_until(s.now() + 50ms);
        s.schedule(5ms, results.Add("b"));
    });
    s.schedule(20ms, [&] {
        CHECK(time.now().time_since_epoch() == 60ms);
        results += "a";
    });

    s.run();
    CHECK(results == "ab");
    CHECK(time.now().time_since_epoch() == 65ms);
}
