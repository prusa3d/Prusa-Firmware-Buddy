#include <feature/chamber/xl_chamber_cooling.hpp>

#include <catch2/catch_test_macros.hpp>

using namespace buddy;
using Mode = XlChamberCooling::Mode;
using Alarm = XlChamberCooling::Alarm;

TEST_CASE("XL chamber mode") {
    constexpr auto border = XlChamberCooling::chamber_heating_threshold;
    CHECK(XlChamberCooling::mode(std::nullopt) == Mode::none);
    CHECK(XlChamberCooling::mode(25) == Mode::cooling);
    CHECK(XlChamberCooling::mode(border) == Mode::cooling);
    CHECK(XlChamberCooling::mode(border + 0.1f) == Mode::heating);
    CHECK(XlChamberCooling::mode(60) == Mode::heating);
}

TEST_CASE("XL chamber cooling step") {
    XlChamberCooling cooling;
    XlChamberCooling::Input input {
        .chamber_temp = std::nullopt,
        .target = std::nullopt,
        .fan_target = pwm_auto,
        .filtration_pwm = PWM255 { 0 },
        .mcu_overheated = false,
        .fan_spinning = true,
        .enclosure_active = true,
    };
    const auto step = [&](std::optional<Temperature> temp) {
        input.chamber_temp = temp;
        return cooling.step(input);
    };

    SECTION("Cooling mode regulates the fan") {
        input.target = 25;
        CHECK(step(24).fan_pwm.value == 0);

        for (int i = 0; i < 100; ++i) {
            step(28);
        }
        const auto out = step(28);
        CHECK(out.fan_pwm == XlChamberCooling::max_auto_pwm);
        CHECK(out.alarm == Alarm::none);
    }

    SECTION("Heating mode does not cool") {
        input.target = 50;
        for (int i = 0; i < 100; ++i) {
            CHECK(step(58).fan_pwm.value == 0);
        }

        input.filtration_pwm = PWM255 { 102 };
        CHECK(step(58).fan_pwm.value == 102);

        input.fan_target = PWM255 { 200 };
        CHECK(step(58).fan_pwm.value == 200);
    }

    SECTION("Overheating protection runs in heating mode") {
        input.target = 50;
        CHECK(step(64.9f).alarm == Alarm::none);

        auto out = step(65);
        CHECK(out.alarm == Alarm::overheating);
        CHECK(out.fan_pwm == FanCooling::max_pwm);

        out = step(70);
        CHECK(out.alarm == Alarm::critical);
        CHECK(out.fan_pwm == FanCooling::max_pwm);

        CHECK(step(60.1f).alarm == Alarm::critical);
        CHECK(step(59.9f).alarm == Alarm::none);
    }

    SECTION("Alarm persists without a temperature") {
        CHECK(step(66).alarm == Alarm::overheating);
        const auto out = step(std::nullopt);
        CHECK(out.alarm == Alarm::overheating);
        CHECK(out.fan_pwm == FanCooling::max_pwm);
    }

    SECTION("MCU overheating forces the fan") {
        input.mcu_overheated = true;
        CHECK(step(25).fan_pwm == FanCooling::max_pwm);
    }

    SECTION("Inactive enclosure only keeps the safety overrides") {
        input.enclosure_active = false;
        input.target = 25;
        input.filtration_pwm = PWM255 { 102 };
        for (int i = 0; i < 100; ++i) {
            CHECK(step(63).fan_pwm.value == 0);
        }
        CHECK(step(66).fan_pwm == FanCooling::max_pwm);
    }
}
