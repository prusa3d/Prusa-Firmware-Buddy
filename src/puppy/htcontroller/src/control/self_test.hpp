/// @file
#pragma once

#include <cstdint>

/// The power switch test, run once at start-up before the control loop may drive the heater.
///
/// Two switches sit in series ahead of the heater: the rail enable, which also feeds the fans, and the heater PWM
/// switch. The shunt sits between them. The test walks both through their four states and judges the rail current
/// at each, so that a switch stuck closed shows as current where none may flow, and a switch stuck open, a missing
/// element or a dead sense chain show as no current where some must:
///
///   step       enable  duty  expected
///   zero       off     off   the amplifier offset alone, taken as the zero of the later steps
///   rail_only  on      off   none: current here is the PWM switch conducting on its own
///   heater_on  on      test  within the configured range, and no sample above the peak limit
///   rail_off   off     test  none: current here is the rail switch conducting on its own
///   all_off    off     off   none
///
/// Every step first lets its output change settle, then judges its windows. The settle is a fixed number of windows,
/// plus the rail's settle time after the enable rises (the capacitor bank charges through the shunt). A step that
/// must read no current is judged on every window after its settle, so a heater running on the rail stops one window
/// after the settle. The range step is judged on the average of its windows. A failure ends the test at once and
/// every later output is off. The hardware over-current latch asserted in any step is a failure. So is a step that
/// does not end within its timeout, for example a rail enable that never reads back high: it fails with the window's
/// current.
///
/// Pure logic: the caller measures, applies the Output and keeps the fans off. Host-testable.
class SelfTest final {
public:
    /// In the order the test runs them. A passed step enters the next one.
    enum class Step : uint8_t {
        zero,
        rail_only,
        heater_on,
        rail_off,
        all_off,
        passed,
        failed,
    };

    struct Config {
        uint16_t duty_permille; ///< the heater duty of the range step
        uint8_t settle_windows; ///< windows skipped after every output change before any judging
        uint8_t measure_windows; ///< windows judged in every step
        uint8_t step_timeout_windows; ///< windows a step may take before it fails
        /// The most a step expecting no current may read, offset-corrected. Also the limit of the offset itself.
        int32_t off_max_ma;
        int32_t on_min_ma; ///< the range step's window average, offset-corrected
        int32_t on_max_ma;
        /// The highest sample the range step may contain, offset-corrected: the loop's own trip, so the test refuses
        /// what the loop would refuse. The sense chain averages the PWM, so a sample is a filtered value, not the
        /// switching peak.
        int32_t peak_max_ma;

        bool operator==(const Config &) const = default;
    };

    struct Input {
        int32_t rail_ma; ///< the window average past the shunt, uncorrected
        int32_t rail_max_ma; ///< the window's highest sample, uncorrected
        bool rail_settled; ///< the enable has been up for the rail's settle time
        bool hw_latch_active;
    };

    struct Output {
        bool enable;
        uint16_t duty_permille;
    };

    /// Keeps a reference to the config, which must outlive the test.
    constexpr explicit SelfTest(const Config &config)
        : config_(config) {}

    /// Once per control window, after that window's current measurement. Returns what to drive from now on.
    [[nodiscard]] Output update(const Input &in);

    /// Starts a test that is not done over from its first step, where both outputs are off. For the caller that
    /// cannot trust its measurement: call it in place of update() and drive both outputs off.
    void restart();

    [[nodiscard]] Step step() const { return step_; }
    /// A step value outside the enum reads as done and not passed, so as failed
    [[nodiscard]] bool done() const { return step_ >= Step::passed; }
    [[nodiscard]] bool passed() const { return step_ == Step::passed; }
    /// The step that failed and what it read, offset-corrected except in the zero step. With the latch asserted, the
    /// window's current.
    [[nodiscard]] Step failed_step() const { return failed_step_; }
    [[nodiscard]] int32_t failed_ma() const { return failed_ma_; }
    [[nodiscard]] int32_t offset_ma() const { return offset_ma_; }
    [[nodiscard]] const Config &config() const { return config_; }

    [[nodiscard]] static constexpr const char *name(Step step) {
        switch (step) {
        case Step::zero:
            return "zero";
        case Step::rail_only:
            return "rail only";
        case Step::heater_on:
            return "heater on";
        case Step::rail_off:
            return "rail off";
        case Step::all_off:
            return "all off";
        case Step::passed:
            return "passed";
        case Step::failed:
            return "failed";
        }
        return "?";
    }

    /// The step a passed step enters. The end states stay where they are.
    [[nodiscard]] static constexpr Step next(Step step) {
        switch (step) {
        case Step::zero:
            return Step::rail_only;
        case Step::rail_only:
            return Step::heater_on;
        case Step::heater_on:
            return Step::rail_off;
        case Step::rail_off:
            return Step::all_off;
        case Step::all_off:
            return Step::passed;
        case Step::passed:
        case Step::failed:
            return step;
        }
        return Step::failed;
    }

    [[nodiscard]] static constexpr Output output_of(Step step, uint16_t duty_permille) {
        switch (step) {
        case Step::rail_only:
            return { true, 0 };
        case Step::heater_on:
            return { true, duty_permille };
        case Step::rail_off:
            return { false, duty_permille };
        case Step::zero:
        case Step::all_off:
        case Step::passed:
        case Step::failed:
            return { false, 0 };
        }
        return { false, 0 };
    }

private:
    void enter(Step step);
    void fail(int32_t ma);
    [[nodiscard]] bool settled(const Input &in) const;

    const Config &config_;
    Step step_ { Step::zero };
    Step failed_step_ { Step::zero };
    int32_t failed_ma_ { 0 };
    int32_t offset_ma_ { 0 };
    uint8_t windows_in_step_ { 0 }; ///< windows seen since the step was entered, saturating
    uint8_t measured_ { 0 }; ///< windows judged so far in this step
    int32_t sum_ma_ { 0 };
};
