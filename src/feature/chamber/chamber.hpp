#pragma once

#include <optional>

#include <option/xl_enclosure_support.h>
#include <option/has_chamber_vents.h>
#include <option/has_xbuddy_extension.h>
#include <option/has_htcontroller.h>
#include <temperature.hpp>
#include <freertos/mutex.hpp>
#include <pwm_utils.hpp>
#include <printers.h>
#include <utils/compact_optional.hpp>

static_assert(!HAS_HTCONTROLLER() || XL_ENCLOSURE_SUPPORT(), "The HT controller chamber is cooled by the XL enclosure fan");

// TODO: Migrate XL Enclosure to use this API (& unify)
// TODO: Add support for controlling MK4 enclosure through GPIO expander

namespace buddy {

/// Everything here should be thread-safe
class Chamber {

public: // Common/utilities
    Chamber() {
        reset();
    }

    struct Capabilities {
        bool temperature_reporting = false;

        bool heating = false;
        bool cooling = false;

        /// Always show temperature control, even if temperature_control_at_this_moment() == false
        /// In that situation, the temperature control widgets will be visible, but disabled
        bool always_show_temperature_control = false;

        /// Maximum temperature the chamber is allowed to reach
        std::optional<Temperature> max_temp = std::nullopt;

        /// \returns whether the chamber can act on a target right now (eg. the Core One
        /// only cools while its chamber fans are on auto)
        inline bool temperature_control_at_this_moment() const {
            return heating || cooling;
        }

        /// \returns whether the printer has temperature control at all, even if not right now
        inline bool temperature_control_generally() const {
            return temperature_control_at_this_moment() || always_show_temperature_control;
        }
    };

    /// \returns What capabilities the chamber has
    Capabilities capabilities() const;

    enum class Backend : uint8_t {
        none,
#if XL_ENCLOSURE_SUPPORT()
        xl_enclosure,
#endif
#if HAS_HTCONTROLLER()
        /// XL chamber heated by the HT controller, cooled by the enclosure fan
        htcontroller,
#endif
#if HAS_XBUDDY_EXTENSION()
        xbuddy_extension,
#endif
    };

    /// \returns the current backend that the chamber is using
    Backend backend() const;

    /// \returns the backend whose fan cools the chamber and is covered by the fan selftest.
    /// The HT controller has no fan of its own: it uses the enclosure fan when the enclosure
    /// is enabled, otherwise none.
    Backend fan_backend() const;

    /// Does the chamber control logic
    /// !!! Only to be called from the marlin thread
    void step();

    /// Set the chamber to initial setup.
    ///
    /// Currently, resets the target temperature to no cooling.
    void reset();

public: // Temperature control
    std::optional<Temperature> current_temperature() const;

    std::optional<Temperature> thermistor_temperature() const;

    std::optional<Temperature> target_temperature() const;

    /// \returns target_temperature(), or nullopt if nothing is acting on it - the target
    /// outlives temperature_control_at_this_moment() (eg. chamber fans switched to manual)
    std::optional<Temperature> effective_target_temperature() const;

    /// Sets the \param target temperature. Can be nullopt if we are not interested in controlling the temperature at all.
    /// \returns the target temperature the chamber was actually set to - might differe because of capabilities().max_temp
    /// !!! MARLIN THREAD ONLY - we don't want to change it under g-code and thermal model hands
    std::optional<Temperature> set_target_temperature(std::optional<Temperature> target);

#if HAS_HTCONTROLLER()
    /// Manual duty of the chamber heater fans (both run together), pwm_auto leaves
    /// them to the heater controller: full speed while heating, off otherwise.
    /// After the heating stops the controller keeps the fans at least at the duty they
    /// ran at until the heater has cooled, whatever is set here.
    /// A manual duty holds until set back to pwm_auto or reset() at the end of a print.
    void set_heater_fan_pwm(PWM255OrAuto pwm);
    [[nodiscard]] PWM255OrAuto heater_fan_pwm() const;

    /// Whether the heated chamber needs every bedlet heated to the bed target.
    /// True while the chamber heater has a target, and after a lost HT controller until the printer is idle;
    /// the bed joins it with the Heat Entire Bed setting.
    /// A bedlet left stable on a gradient target below the warm air reads as a temperature peak on the modular bed.
    [[nodiscard]] bool requests_entire_bed_heating() const;
#endif

#if HAS_CHAMBER_VENTS()
    /// Check the state of chamber grills (vents). Can be open/closed based on chamber target temperature
    /// @param fil_target The target chamber temperature to base the vent decision on
    /// !HAS TO BE CALLED FROM DEFAULT THREAD ONLY!
    void manage_ventilation_state(std::optional<Temperature> fil_target);

    /// Close the vents at the end of a print, if they are known to be open
    /// and vent control is set to automatic.
    /// !HAS TO BE CALLED FROM DEFAULT THREAD ONLY!
    void close_vents_after_print();

    enum class VentState : uint8_t {
        open,
        closed,
    };

    inline void set_vent_state(VentState new_state) { vent_state_ = new_state; }
#endif

private:
    mutable freertos::Mutex mutex_;

    std::optional<Temperature> thermistor_temperature_;
    std::optional<Temperature> target_temperature_;

#if HAS_HTCONTROLLER()
    bool heat_whole_bed_ = false;
#endif

#if HAS_CHAMBER_VENTS()
    /// Nullopt = unknown state
    CompactOptional<VentState, static_cast<VentState>(0xff)> vent_state_ = std::nullopt;
#endif

    Capabilities capabilities_nolock() const;

#if HAS_HTCONTROLLER()
    /// The controller is polled and written on the puppy bus every 250 ms, a finer step changes nothing
    static constexpr uint32_t htcontroller_step_period_ms = 100;
    uint32_t htcontroller_last_step_ms_ = 0;

    /// Exchanges the chamber temperature and the heating target with the HT controller
    void step_htcontroller_nolock();
#endif
};

Chamber &chamber();

} // namespace buddy
