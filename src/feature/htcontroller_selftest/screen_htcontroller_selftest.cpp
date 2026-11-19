/// @file
#include "screen_htcontroller_selftest.hpp"

#include <common/fsm_base_types.hpp>
#include <guiconfig/GuiDefaults.hpp>
#include <i18n.h>
#include <img_resources.hpp>
#include <standard_frame/frame_prompt.hpp>
#include <standard_frame/frame_wait.hpp>
#include <string_view_utf8.hpp>

namespace {

constexpr auto txt_title = N_("Chamber Heater Test");
constexpr auto txt_fan_check = N_("Checking the chamber heater fan.");
constexpr auto txt_cooldown = N_("The chamber is too warm for the test. Waiting for it to cool down.\n\nChamber: %d °C\nCools to: %d °C\nTime left: %d min");
constexpr auto txt_close_enclosure = N_("Close the enclosure.\n\nThe chamber and the heatbed are going to be heated.");
constexpr auto txt_heating = N_("Heating the chamber. Keep the enclosure closed.\n\nChamber: %d °C\nHeats to: %d °C\nTime left: %d min");

constexpr const char *failure_text(HtControllerSelftestFailure failure) {
    switch (failure) {
    case HtControllerSelftestFailure::not_ready:
        return N_("The chamber heater does not respond or a temperature reading is missing.");
    case HtControllerSelftestFailure::heater_fault:
        return N_("The chamber heater reports a fault.");
    case HtControllerSelftestFailure::fan:
        return N_("The speed of the chamber heater fan is out of range.");
    case HtControllerSelftestFailure::cooldown:
        return N_("The chamber did not cool down in time.");
    case HtControllerSelftestFailure::no_heating:
        return N_("No temperature rose in time. The chamber heater does not heat.");
    case HtControllerSelftestFailure::chamber_sensor:
        return N_("The chamber temperature did not rise in time. Check that the enclosure is closed.");
    case HtControllerSelftestFailure::heater_sensor:
        return N_("A temperature inside the chamber heater did not rise in time.");
    }
    // The value comes over the FSM data, show at least something for an unknown one
    return N_("The chamber heater test failed.");
}

class FrameTemperature : public FramePrompt {
public:
    FrameTemperature(window_frame_t *parent, FSMAndPhase fsm_phase, const char *text)
        : FramePrompt(parent, fsm_phase, _(txt_title), string_view_utf8::MakeNULLSTR())
        , text(text) {}

    void update(fsm::PhaseData data) {
        const auto temperatures = fsm::deserialize_data<HtControllerSelftestTemperatureData>(data);
        const int time_left_min = (temperatures.time_left_s + 59) / 60;
        info.SetText(_(text).formatted(params, static_cast<int>(temperatures.current_c), static_cast<int>(temperatures.wanted_c), time_left_min));
        // The text keeps the same reference when only the values change, so it would not be redrawn
        info.Invalidate();
    }

private:
    const char *text;
    StringViewUtf8Parameters<24> params;
};

class FrameFailed : public FramePrompt {
public:
    FrameFailed(window_frame_t *parent, FSMAndPhase fsm_phase)
        : FramePrompt(parent, fsm_phase, _(txt_title), string_view_utf8::MakeNULLSTR()) {}

    void update(fsm::PhaseData data) {
        info.SetText(_(failure_text(fsm::deserialize_data<HtControllerSelftestFailure>(data))));
    }
};

using Frames = FrameDefinitionList<ScreenHtControllerSelftest::FrameStorage,
    FrameDefinition<PhaseHtControllerSelftest::fan_check, FrameWait, txt_fan_check>,
    FrameDefinition<PhaseHtControllerSelftest::cooldown, FrameTemperature, PhaseHtControllerSelftest::cooldown, txt_cooldown>,
    FrameDefinition<PhaseHtControllerSelftest::close_enclosure, FramePrompt, PhaseHtControllerSelftest::close_enclosure, txt_title, txt_close_enclosure>,
    FrameDefinition<PhaseHtControllerSelftest::heating, FrameTemperature, PhaseHtControllerSelftest::heating, txt_heating>,
    FrameDefinition<PhaseHtControllerSelftest::failed, FrameFailed, PhaseHtControllerSelftest::failed>>;

} // namespace

ScreenHtControllerSelftest::ScreenHtControllerSelftest()
    : ScreenFSM { N_("CHAMBER HEATER TEST"), GuiDefaults::RectScreenNoHeader } {
    header.SetIcon(&img::selftest_16x16);
    CaptureNormalWindow(inner_frame);
    create_frame();
}

ScreenHtControllerSelftest::~ScreenHtControllerSelftest() {
    destroy_frame();
}

void ScreenHtControllerSelftest::create_frame() {
    Frames::create_frame(frame_storage, get_phase(), &inner_frame);
}

void ScreenHtControllerSelftest::destroy_frame() {
    Frames::destroy_frame(frame_storage, get_phase());
}

void ScreenHtControllerSelftest::update_frame() {
    Frames::update_frame(frame_storage, get_phase(), fsm_base_data.GetData());
}
