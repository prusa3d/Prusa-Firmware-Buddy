#include <feature/chamber/fan_cooling.hpp>

#include <catch2/catch_test_macros.hpp>

using namespace buddy;

TEST_CASE("XL chamber cooling thresholds") {
    FanCooling cooling;
    static constexpr FanCooling::FanPWM max_auto_pwm { 100 };

    const auto step = [&](Temperature current_temperature) {
        // Heating chamber: no cooling target, the fan is on auto
        auto result = cooling.compute_pwm_step(current_temperature, std::nullopt, pwm_auto, max_auto_pwm);
        return cooling.apply_pwm_overrides(true, result);
    };

    STATIC_REQUIRE(FanCooling::overheating_temp == 65.0f);
    STATIC_REQUIRE(FanCooling::critical_temp == 70.0f);
    STATIC_REQUIRE(FanCooling::recovery_temp == 60.0f);

    SECTION("Below overheating the fan stays off") {
        REQUIRE(step(64.9f).value == 0);
        REQUIRE_FALSE(cooling.get_overheating_temp_flag());
    }

    SECTION("Overheating forces full speed until recovery") {
        REQUIRE(step(65.0f) == cooling.max_pwm);
        REQUIRE(cooling.get_overheating_temp_flag());
        REQUIRE_FALSE(cooling.get_critical_temp_flag());

        REQUIRE(step(60.1f) == cooling.max_pwm);
        REQUIRE(cooling.get_overheating_temp_flag());

        step(59.9f);
        REQUIRE_FALSE(cooling.get_overheating_temp_flag());
        REQUIRE(step(59.9f).value == 0);
    }

    SECTION("Critical temperature") {
        REQUIRE(step(70.0f) == cooling.max_pwm);
        REQUIRE(cooling.get_critical_temp_flag());

        step(59.9f);
        REQUIRE_FALSE(cooling.get_critical_temp_flag());
    }
}
