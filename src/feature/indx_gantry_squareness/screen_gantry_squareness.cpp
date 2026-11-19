/// @file
#include "screen_gantry_squareness.hpp"

#include "indx_gantry_squareness.hpp"
#include <common/fsm_base_types.hpp>
#include <guiconfig/GuiDefaults.hpp>
#include <i18n.h>
#include <img_resources.hpp>
#include <gui/auto_layout.hpp>
#include <standard_frame/frame_prompt.hpp>
#include <standard_frame/frame_qr_prompt.hpp>
#include <standard_frame/frame_title_text_image_prompt.hpp>
#include <standard_frame/frame_wait.hpp>
#include <string_view_utf8.hpp>
#include <window_icon.hpp>

#include <option/has_gantry_squareness_fixture.h>

#include <cstdlib>

namespace {

constexpr auto txt_title = N_("Gantry Squareness Check");
constexpr auto txt_preparing = N_("Preparing the printer. Please wait.");

#if HAS_GANTRY_SQUARENESS_FIXTURE()

constexpr auto txt_intro = N_("The printer will check gantry squareness by moving each end of the gantry against the fixture.");
constexpr auto txt_insert_fixture_left = N_("Insert the fixture behind the gantry's left end.\nPress the beveled edge until seated, then Continue.\n\nNo fixture? Press Skip to check manually.");
constexpr auto txt_move_fixture_right = N_("Move the fixture behind the gantry's right end.\nPress the beveled edge until seated, then Continue.");
constexpr auto txt_remove_fixture = N_("Remove the fixture to complete the check.");
constexpr auto txt_remove_fixture_still_inserted = N_("Remove the fixture before continuing.");
constexpr auto txt_result_error = N_("The measurement failed. Press Retry to try again.");
constexpr auto txt_result_ok = N_("Measured skew: %0.2f mm (limit: %0.2f mm)\n\nThe gantry is square. Remove the fixture to continue.");
constexpr auto txt_result_skewed = N_("Measured skew: %0.2f mm (limit: %0.2f mm)\n\nThe gantry is not square. Remove the fixture, then follow the instructions to correct the alignment.");

constexpr const img::Resource *img_insert_fixture_left = &img::gantry_squareness_fixture_left;
constexpr const img::Resource *img_move_fixture_right = &img::gantry_squareness_fixture_right;

constexpr auto txt_title_fixture_not_detected = N_("Fixture Not Detected");
constexpr auto txt_title_fixture_still_inserted = N_("Fixture Still Inserted");

/// Fixture prompt, titled differently when asking again after the fixture was not detected
class FrameFixturePrompt : public FrameTitleTextImagePrompt {
public:
    using FrameTitleTextImagePrompt::FrameTitleTextImagePrompt;

    void update(fsm::PhaseData data) {
        if (fsm::deserialize_data<FixturePromptData>(data).not_detected) {
            title.SetText(_(txt_title_fixture_not_detected));
        }
    }
};

/// Fixture removal prompt, worded differently when asking again after the fixture was still in
class FrameFixtureRemovePrompt : public FramePrompt {
public:
    using FramePrompt::FramePrompt;

    void update(fsm::PhaseData data) {
        if (fsm::deserialize_data<FixturePromptData>(data).still_inserted) {
            title.SetText(_(txt_title_fixture_still_inserted));
            info.SetText(_(txt_remove_fixture_still_inserted));
        }
    }
};

#else

constexpr auto txt_intro = N_("The printer will measure the gantry skew by touching the outermost docks with the empty printhead.");
constexpr auto txt_remove_nozzles = N_("Remove the nozzles from docks 1 and 8 (if you have them), then press continue.");

constexpr auto txt_reinsert_nozzles = N_("Put the nozzles back into docks 1 and 8 (if you have them).");

constexpr const img::Resource *img_remove_nozzles = &img::gantry_squareness_remove;
constexpr const img::Resource *img_reinsert_nozzles = &img::gantry_squareness_insert;

// FramePrompt's layout with the dock-row image squeezed between the text and the radio
constexpr std::array nozzle_image_layout {
    StackLayoutItem { .height = 32, .margin_side = 16, .margin_bottom = 4 }, // Title
    StackLayoutItem { .height = 2, .margin_side = 16 }, // Line below title
    StackLayoutItem { .height = StackLayoutItem::stretch, .margin_side = 16, .margin_top = 8 }, // Text
    StackLayoutItem { .height = 128, .margin_bottom = 8 }, // Dock-row image (80 % of the display width)
    standard_stack_layout::for_radio,
};

/// FramePrompt with the dock-row image below the text
class FrameNozzleImagePrompt : public FramePrompt {
public:
    FrameNozzleImagePrompt(window_frame_t *parent, FSMAndPhase fsm_phase, const string_view_utf8 &txt_title, const string_view_utf8 &txt_info, const img::Resource *img_res)
        : FramePrompt(parent, fsm_phase, txt_title, txt_info)
        , icon(parent, Rect16(), img_res) {
        icon.SetAlignment(Align_t::Center());

        std::array<window_t *, nozzle_image_layout.size()> windows { &title, &title_line, &info, &icon, &radio };
        layout_vertical_stack(parent->GetRect(), windows, nozzle_image_layout);
    }

private:
    window_icon_t icon;
};

constexpr auto txt_result_error = N_("The measurement failed. Check that the outermost docks are empty, then retry.");
constexpr auto txt_result_ok = N_("Measured skew: %0.2f mm (limit %0.2f mm)\n\nThe gantry is square.");
constexpr auto txt_result_skewed = N_("Measured skew: %0.2f mm (limit %0.2f mm)\n\nThe gantry is not square. Continue to align it.");

#endif

constexpr auto txt_measuring = N_("Measuring gantry squareness. Please wait.");
constexpr auto txt_align_gantry = N_("Move the print head to the rear of the printer.\nCheck for gaps between the gantry and the tensioners at both ends. If there is a gap, scan the QR code and follow the guide to align the gantry.");

constexpr const char *qr_belt_calibration = "core-belt-calibration";

class FrameResultOk : public FramePrompt {
public:
    FrameResultOk(window_frame_t *parent, FSMAndPhase fsm_phase)
        : FramePrompt(parent, fsm_phase, _(txt_title), string_view_utf8::MakeNULLSTR()) {}

    void update(fsm::PhaseData data) {
        const auto result = fsm::deserialize_data<SquarenessData>(data);
        info.SetText(_(txt_result_ok).formatted(params, static_cast<double>(std::abs(result.dy_um) / 1000.f), static_cast<double>(indx_gantry_squareness::dy_limit_mm)));
    }

private:
    StringViewUtf8Parameters<16> params;
};

class FrameResultSkewed : public FrameQRPrompt {
public:
    FrameResultSkewed(window_frame_t *parent, FSMAndPhase fsm_phase)
        : FrameQRPrompt(parent, fsm_phase, string_view_utf8::MakeNULLSTR(), qr_belt_calibration) {}

    void update(fsm::PhaseData data) {
        const auto result = fsm::deserialize_data<SquarenessData>(data);
        set_info_text(_(txt_result_skewed).formatted(params, static_cast<double>(std::abs(result.dy_um) / 1000.f), static_cast<double>(indx_gantry_squareness::dy_limit_mm)));
    }

private:
    StringViewUtf8Parameters<16> params;
};

class FrameAlignGantry : public FrameQRPrompt {
public:
    FrameAlignGantry(window_frame_t *parent, FSMAndPhase fsm_phase)
        : FrameQRPrompt(parent, fsm_phase, _(txt_align_gantry), qr_belt_calibration) {}
};

class FrameResultFailed : public FrameQRPrompt {
public:
    FrameResultFailed(window_frame_t *parent, FSMAndPhase fsm_phase)
        : FrameQRPrompt(parent, fsm_phase, _(txt_result_error), qr_belt_calibration) {}
};

using Frames = FrameDefinitionList<ScreenGantrySquareness::FrameStorage,
    FrameDefinition<PhaseGantrySquareness::intro, FramePrompt, PhaseGantrySquareness::intro, txt_title, txt_intro>,
    FrameDefinition<PhaseGantrySquareness::preparing, FrameWait, txt_preparing>,
#if HAS_GANTRY_SQUARENESS_FIXTURE()
    FrameDefinition<PhaseGantrySquareness::insert_fixture_left, FrameFixturePrompt, PhaseGantrySquareness::insert_fixture_left, txt_title, txt_insert_fixture_left, img_insert_fixture_left>,
    FrameDefinition<PhaseGantrySquareness::move_fixture_right, FrameFixturePrompt, PhaseGantrySquareness::move_fixture_right, txt_title, txt_move_fixture_right, img_move_fixture_right>,
    FrameDefinition<PhaseGantrySquareness::remove_fixture, FrameFixtureRemovePrompt, PhaseGantrySquareness::remove_fixture, txt_title, txt_remove_fixture>,
#else
    FrameDefinition<PhaseGantrySquareness::remove_nozzles, FrameNozzleImagePrompt, PhaseGantrySquareness::remove_nozzles, txt_title, txt_remove_nozzles, img_remove_nozzles>,
    FrameDefinition<PhaseGantrySquareness::reinsert_nozzles, FrameNozzleImagePrompt, PhaseGantrySquareness::reinsert_nozzles, txt_title, txt_reinsert_nozzles, img_reinsert_nozzles>,
#endif
    FrameDefinition<PhaseGantrySquareness::measuring, FrameWait, txt_measuring>,
    FrameDefinition<PhaseGantrySquareness::result_ok, FrameResultOk, PhaseGantrySquareness::result_ok>,
    FrameDefinition<PhaseGantrySquareness::result_skewed, FrameResultSkewed, PhaseGantrySquareness::result_skewed>,
    FrameDefinition<PhaseGantrySquareness::align_gantry, FrameAlignGantry, PhaseGantrySquareness::align_gantry>,
    FrameDefinition<PhaseGantrySquareness::result_failed, FrameResultFailed, PhaseGantrySquareness::result_failed>>;

} // namespace

ScreenGantrySquareness::ScreenGantrySquareness()
    : ScreenFSM { N_("GANTRY SQUARENESS"), GuiDefaults::RectScreenNoHeader } {
    header.SetIcon(&img::selftest_16x16);
    CaptureNormalWindow(inner_frame);
    create_frame();
}

ScreenGantrySquareness::~ScreenGantrySquareness() {
    destroy_frame();
}

void ScreenGantrySquareness::create_frame() {
    Frames::create_frame(frame_storage, get_phase(), &inner_frame);
}

void ScreenGantrySquareness::destroy_frame() {
    Frames::destroy_frame(frame_storage, get_phase());
}

void ScreenGantrySquareness::update_frame() {
    Frames::update_frame(frame_storage, get_phase(), fsm_base_data.GetData());
}
