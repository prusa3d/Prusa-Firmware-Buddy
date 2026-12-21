#include <catch2/catch_test_macros.hpp>
#include <link_content/chamber_light.hpp>
#include <string>

using namespace nhttp::link_content;

TEST_CASE("Chamber light percentages round trip through the LED setting") {
    CHECK(parse_chamber_light("0") == 0);
    CHECK(parse_chamber_light("50") == 127);
    CHECK(parse_chamber_light("100") == 255);
    for (unsigned percent = 0; percent <= 100; ++percent) {
        const auto brightness = parse_chamber_light(std::to_string(percent));
        REQUIRE(brightness.has_value());
        CHECK(chamber_light_percent(*brightness) == percent);
    }
}

TEST_CASE("Chamber light requires a complete percentage in range") {
    for (auto value : { "", "-1", "+1", " 1", "50%", "1.5", "2/3", "101", "256", "1000" }) {
        CAPTURE(value);
        CHECK_FALSE(parse_chamber_light(value).has_value());
    }
}
