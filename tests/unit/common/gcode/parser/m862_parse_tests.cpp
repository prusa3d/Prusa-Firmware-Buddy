#include <catch2/catch_test_macros.hpp>
#include <marlin_stubs/M862_parse.hpp>

using namespace m862_parse;

TEST_CASE("m862_parse::parse_string_p_command") {
    SECTION("M862.3 model name formats") {
        auto r = parse_string_p_command("M862.3 P \"MK4S\"");
        CHECK(!r.has_q);
        CHECK(!r.tool.has_value());
        REQUIRE(r.p_str.has_value());
        CHECK(*r.p_str == "MK4S");

        r = parse_string_p_command("M862.3 P\"COREONE\" ; printer check");
        CHECK(!r.has_q);
        REQUIRE(r.p_str.has_value());
        CHECK(*r.p_str == "COREONE");

        r = parse_string_p_command("M862.3 PMK4S");
        REQUIRE(r.p_str.has_value());
        CHECK(*r.p_str == "MK4S");

        r = parse_string_p_command("M862.3 Q");
        CHECK(r.has_q);
        CHECK(!r.p_str.has_value());
    }

    SECTION("M862.4 firmware version formats") {
        auto r = parse_string_p_command("M862.4 P6.1.3");
        REQUIRE(r.p_str.has_value());
        CHECK(*r.p_str == "6.1.3");

        r = parse_string_p_command("M862.4 P6.1.3-RC1+1234 ; fw check");
        REQUIRE(r.p_str.has_value());
        CHECK(*r.p_str == "6.1.3-RC1+1234");

        r = parse_string_p_command("M862.4 P \"6.1.3\"");
        REQUIRE(r.p_str.has_value());
        CHECK(*r.p_str == "6.1.3");

        r = parse_string_p_command("M862.4 P 6.1.3");
        REQUIRE(r.p_str.has_value());
        CHECK(*r.p_str == "6.1.3");
    }

    SECTION("M862.6 feature names with spaces") {
        auto r = parse_string_p_command("M862.6 P\"Input Shaper\"");
        CHECK(!r.has_q);
        REQUIRE(r.p_str.has_value());
        CHECK(*r.p_str == "Input Shaper");
        CHECK(iequals(trim(*r.p_str), "input shaper"));

        r = parse_string_p_command("M862.6 P \" HT Hotend \"");
        REQUIRE(r.p_str.has_value());
        CHECK(trim(*r.p_str) == "HT Hotend");
    }

    SECTION("Quoted strings with embedded parameter letters and Q/T flags") {
        // 'Q' and 'T' inside quotes must not trigger Q or T parameters
        auto r = parse_string_p_command("M862.6 P\"QTEST\"");
        CHECK(!r.has_q);
        CHECK(!r.tool.has_value());
        REQUIRE(r.p_str.has_value());
        CHECK(*r.p_str == "QTEST");

        // Q0 means query disabled
        r = parse_string_p_command("M862.3 Q0 P\"MK4S\"");
        CHECK(!r.has_q);
        REQUIRE(r.p_str.has_value());
        CHECK(*r.p_str == "MK4S");

        // Bare P must not swallow following parameter
        r = parse_string_p_command("M862.3 P T1");
        CHECK(!r.p_str.has_value());
        REQUIRE(r.tool.has_value());
        CHECK(*r.tool == 1);

        // Empty quoted string
        r = parse_string_p_command("M862.3 P\"\"");
        REQUIRE(r.p_str.has_value());
        CHECK(r.p_str->empty());
    }
}
