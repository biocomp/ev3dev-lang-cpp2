#include <server.h>
#include <catch2/catch.hpp>

#include <fmt/format.h>

using namespace ev3plotter;
using namespace Catch::literals;

namespace {
    ServerMessage parse_and_expect_message(std::string_view message) {
        INFO("Message: " << message);
        const auto result{detail::parse_message(message)};
        REQUIRE(result.index() == 0);
        return std::get<ServerMessage>(result);
    }

    void parse_and_expect_error(std::string_view message, std::string_view expectedError) {
        INFO("Message: " << message);
        const auto result{detail::parse_message(message)};
        REQUIRE(result.index() == 1);
        REQUIRE(std::get<detail::ParseError>(result).Error == expectedError);
    }
}

TEST_CASE("Parsing unknown command fails", "[gcode][parser]") {
    parse_and_expect_error("unknown", "Unknown GCode command 'unknown'");
}

TEST_CASE("Parsing G0/G1", "[gcode][parser][move]") {
    const auto command{GENERATE("G0", "G1", "G00", "G01")};
    CAPTURE(command);
    const auto message{parse_and_expect_message(fmt::format("{} X1.1 Y2.2 Z-3.3 F100.1", command))};
    CHECK(message.Command == GCodeCommand::Go);
    REQUIRE(message.X.has_value());
    REQUIRE(message.Y.has_value());
    REQUIRE(message.Z.has_value());
    REQUIRE(message.F.has_value());
    CHECK(*message.X == 1.1_a);
    CHECK(*message.Y == 2.2_a);
    CHECK(*message.Z == -3.3_a);
    CHECK(*message.F == 100.1_a);
}

TEST_CASE("Parsing incomplete G0", "[gcode][parser][move]") {
    const auto message{parse_and_expect_message("G0 X1.1 Z-3.3")};
    CHECK(message.Command == GCodeCommand::Go);
    REQUIRE(message.X.has_value());
    REQUIRE(message.Z.has_value());
    CHECK(*message.X == 1.1_a);
    CHECK_FALSE(message.Y.has_value());
    CHECK(*message.Z == -3.3_a);
    CHECK_FALSE(message.F.has_value());
}

TEST_CASE("G0 failures", "[gcode][parser][move]") {
    const auto [input, error]{GENERATE(table<const char*, const char*>({
        {"G", "Could not parse '' command number"},
        {"G X10", "Could not parse '' command number"},
        {"Ga X10", "Could not parse 'a' command number"},
        {"G0 X", "Could not parse '' into float"},
        {"G0 X1 Y-1 Z", "Could not parse '' into float"},
        {"G0 Xaa", "Could not parse 'aa' into float"}
    }))};
    parse_and_expect_error(input, error);
}

TEST_CASE("Parsing simple commands", "[gcode][parser]") {
    const auto [input, expected]{GENERATE(table<const char*, GCodeCommand>({
        {"G20", GCodeCommand::UseInches},
        {"G21", GCodeCommand::UseMm},
        {"G90", GCodeCommand::AbsolutePositioning},
        {"G91", GCodeCommand::RelativePositioning}
    }))};
    CAPTURE(input);
    const auto message{parse_and_expect_message(input)};
    CHECK(message.Command == expected);
}

TEST_CASE("Parsing 'G28' command", "[gcode][parser]") {
    const auto message{parse_and_expect_message("G28")};
    CHECK(message.Command == GCodeCommand::Home);
    CHECK_FALSE(message.X.has_value());
    CHECK_FALSE(message.Y.has_value());
    CHECK_FALSE(message.Z.has_value());
}

TEST_CASE("Parsing 'G28 X Z' command", "[gcode][parser]") {
    const auto message{parse_and_expect_message("G28 X Z")};
    CHECK(message.Command == GCodeCommand::Home);
    REQUIRE(message.X.has_value());
    REQUIRE(message.Z.has_value());
    CHECK(*message.X == 1._a);
    CHECK_FALSE(message.Y.has_value());
    CHECK(*message.Z == 1._a);
}

TEST_CASE("G28 failures", "[gcode][parser]") {
    const auto [input, error]{GENERATE(table<const char*, const char*>({
        {"G28 Xx", "Unexpected value 'Xx' in G28 command"},
        {"G28 XY", "Unexpected value 'XY' in G28 command"},
        {"G28 X Zz", "Unexpected value 'Zz' in G28 command"}
    }))};
    parse_and_expect_error(input, error);
}
