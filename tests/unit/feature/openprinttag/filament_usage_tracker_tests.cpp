#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <test_utils/formatters.hpp>
#include <feature/openprinttag/filament_usage_tracker/filament_usage_tracker.hpp>
#include <feature/openprinttag/detail/requests_base.hpp>
#include <feature/openprinttag/requests_read.hpp>
#include <feature/filament_tracker/filament_tracker.hpp>
#include <marlin_server.hpp>
#include <freertos/timing.hpp>
#include <set>
#include <utils/byte_utils.hpp>

using namespace buddy;
using namespace buddy::openprinttag;

using Items = std::vector<uint8_t>;

using VirtualExtension = VirtualToolIndexExtension;
using PhysicalExtension = PhysicalToolIndexExtension;
using GcodeExtension = GcodeToolIndexExtension;

std::set<uint8_t> enabled_physical_tools;
std::set<uint8_t> enabled_virtual_tools;

template <>
bool PhysicalToolIndex::is_enabled() const {
    const auto &self = static_cast<const PhysicalToolIndex &>(*this);
    return enabled_physical_tools.contains(self.to_raw());
}

template <>
bool VirtualToolIndex::is_enabled() const {
    const auto &self = static_cast<const VirtualToolIndex &>(*this);
    return enabled_virtual_tools.contains(self.to_raw());
}

namespace std {
inline ostream &operator<<(ostream &os, VirtualToolIndex o) {
    os << "tool(" << (int)o.to_raw() << ")";
    return os;
}

} // namespace std

inline VirtualToolIndex tool(uint8_t i) {
    return VirtualToolIndex::from_raw(i);
}

inline ToolTag tag(uint8_t i) {
    // +1 to avoid 0b0 which is no_tag_hash
    return ToolTag { tool(i), ToolTag::UIDHash(i + 1) };
}

std::unordered_map<uint8_t, ToolTag> assigned_tags;

namespace buddy::openprinttag {

class FilamentUsageTrackerTester {

public:
    VirtualToolIndex current_tool() {
        return instance.current_tool_;
    }

private:
    FilamentUsageTracker &instance = filament_usage_tracker();
};

FilamentUsageTrackerTester tester;

} // namespace buddy::openprinttag

void Request::issue() {
}

std::optional<ToolTag> ToolTag::for_tool_assigned(VirtualToolIndex tool) {
    auto it = assigned_tags.find(tool.to_raw());
    if (it != assigned_tags.end()) {
        return it->second;
    } else {
        return std::nullopt;
    }
}

std::optional<ToolTag> ToolTag::for_tool_ephemeral(VirtualToolIndex tool) {
    return for_tool_assigned(tool);
}

/// Does one step for all tools
void step_tracker() {
    const auto old_jobs = executed_job_count;

    auto prev_tool = tester.current_tool();
    size_t steps = 0;

    do {
        prev_tool = tester.current_tool();
        steps++;

        freertos::millis_val += FilamentUsageTracker::step_limiter_interval_ms;
        filament_usage_tracker().step();

    } while (tester.current_tool() == prev_tool || tester.current_tool() != VirtualToolIndex::from_raw(0));

    // step() should have serviced each tool by one step, except when there was an async job issued
    CHECK(steps == VirtualToolIndex::count + (executed_job_count - old_jobs));
}

/// Clears the global stub state and lets the tracker forget all tags, so that the test cases do not depend on their order
void reset_test_state() {
    assigned_tags.clear();
    stub_data.clear();
    stub_write_errors.clear();
    write_count = 0;
    marlin_server::shown_warnings.clear();
    marlin_server::cleared_warnings.clear();
    for (VirtualToolIndex tool : VirtualToolIndex::all()) {
        filament_tracker().extruded_distances[tool] = 0;
    }

    step_tracker();
}

TEST_CASE("buddy::openprinttag::filament_usage_tracker") {
    reset_test_state();
    auto &tracker = filament_usage_tracker();

    // Test that this does nothing
    step_tracker();
    for (VirtualToolIndex tool : VirtualToolIndex::all()) {
        CHECK(!tracker.is_tracking(tool));
    }

    assigned_tags.emplace(0, tag(0));

    const float full_length = 1000;
    const float full_weight = 500;
    const float pre_consumed_weight = 10;
    stub_data[tag(0).field(MainField::nominal_full_length)] = full_length;
    stub_data[tag(0).field(MainField::actual_netto_full_weight)] = full_weight;
    stub_data[tag(0).field(AuxField::consumed_weight)] = pre_consumed_weight;

    assigned_tags.emplace(1, tag(1));
    stub_data[tag(1).field(MainField::nominal_full_length)] = full_length;

    // The tracker should now pick up the new tools and start tracking
    step_tracker();
    CHECK(tracker.is_tracking(tool(0)));

    {
        const auto report = tracker.filament_report(tool(0));
        REQUIRE(report.has_value());
        CHECK_FALSE(report->full_weight_is_nominal);
        CHECK(report->full_weight_g == full_weight);
        CHECK(report->remaining_weight_g == full_weight - pre_consumed_weight);
    }

    // Cannot track - missing full_legth
    CHECK(!tracker.is_tracking(tool(1)));

    filament_usage_tracker().flush({ .tools = AllTools {} });
    step_tracker();

    // The tracker had no usage to write, so nothing should have been written
    CHECK(write_count == 0);

    // Extrude standard amount
    {
        const float extruded_dist = 50;
        filament_tracker().extruded_distances[tool(0)] = extruded_dist;
        filament_usage_tracker().flush({ .tools = AllTools {} });
        step_tracker();
        REQUIRE(stub_data.contains(tag(0).field(AuxField::consumed_weight)));
        CHECK(stub_data.size() == 4);

        const float consumed_weight = pre_consumed_weight + extruded_dist / full_length * full_weight;
        CHECK(std::any_cast<float>(stub_data[tag(0).field(AuxField::consumed_weight)]) == consumed_weight);

        {
            const auto report = tracker.filament_report(tool(0));
            REQUIRE(report.has_value());
            CHECK(report->remaining_weight_g == full_weight - consumed_weight);
        }
    }

    // Extrude more than what is supposed to be on the spool
    {
        filament_tracker().extruded_distances[tool(0)] = full_length + 100;
        filament_usage_tracker().flush({ .tools = AllTools {} });
        step_tracker();

        const float consumed_weight = pre_consumed_weight + (full_length + 100) / full_length * full_weight;
        CHECK(std::any_cast<float>(stub_data[tag(0).field(AuxField::consumed_weight)]) == consumed_weight);
        CHECK(consumed_weight > full_weight);

        // Should crop to zero

        {
            const auto report = tracker.filament_report(tool(0));
            REQUIRE(report.has_value());
            CHECK(report->remaining_weight_g == 0);
        }
    }
}

TEST_CASE("buddy::openprinttag::filament_usage_tracker disabled radio") {
    reset_test_state();
    auto &tracker = filament_usage_tracker();

    const ToolTag new_tag { tool(1), ToolTag::UIDHash(100) };
    assigned_tags.insert_or_assign(1, new_tag);
    stub_data[new_tag.field(MainField::actual_netto_full_weight)] = 500.0f;
    stub_data[new_tag.field(MainField::nominal_full_length)] = Request::Error::radio_disabled;
    step_tracker();
    CHECK_FALSE(tracker.is_tracking(tool(1)));

    INFO("The init is still pending and succeeds once the read does");
    stub_data[new_tag.field(MainField::nominal_full_length)] = 1000.0f;
    step_tracker();
    CHECK(tracker.is_tracking(tool(1)));

    assigned_tags.erase(1);
    step_tracker();
    stub_data.clear();
    write_count = 0;
}

namespace {

constexpr float full_length_mm = 1000;
constexpr float full_weight_g = 500;

ToolTag assign_tracked_tag(uint8_t uid_hash) {
    const ToolTag tag { tool(0), ToolTag::UIDHash(uid_hash) };
    assigned_tags.insert_or_assign(0, tag);
    stub_data[tag.field(MainField::nominal_full_length)] = full_length_mm;
    stub_data[tag.field(MainField::actual_netto_full_weight)] = full_weight_g;
    step_tracker();
    REQUIRE(filament_usage_tracker().is_tracking(tool(0)));
    return tag;
}

void extrude_and_flush(uint32_t distance_mm) {
    filament_tracker().extruded_distances[tool(0)] += distance_mm;
    filament_usage_tracker().flush({ .tools = AllTools {} });
}

using Warnings = std::vector<WarningType>;

} // namespace

TEST_CASE("buddy::openprinttag::filament_usage_tracker init read with an unrecoverable error") {
    reset_test_state();
    auto &tracker = filament_usage_tracker();

    const ToolTag tag { tool(1), ToolTag::UIDHash(100) };
    assigned_tags.insert_or_assign(1, tag);
    stub_data[tag.field(MainField::actual_netto_full_weight)] = full_weight_g;

    const auto error = GENERATE(Request::Error::not_implemented, Request::Error::write_protected);
    CAPTURE(std::to_underlying(error));
    stub_data[tag.field(MainField::nominal_full_length)] = error;
    step_tracker();
    CHECK_FALSE(tracker.is_tracking(tool(1)));
    CHECK(marlin_server::shown_warnings == Warnings { WarningType::OpenPrintTagCannotTrack });

    INFO("The tag is not read again");
    stub_data[tag.field(MainField::nominal_full_length)] = full_length_mm;
    step_tracker();
    CHECK_FALSE(tracker.is_tracking(tool(1)));
}

TEST_CASE("buddy::openprinttag::filament_usage_tracker write errors that stop tracking") {
    reset_test_state();
    auto &tracker = filament_usage_tracker();
    const ToolTag tag = assign_tracked_tag(101);

    // field_not_present is the reader's answer for a tag without an aux region; the others are unexpected for this write
    const auto error = GENERATE(Request::Error::field_not_present, Request::Error::wrong_field_type, Request::Error::not_implemented);
    CAPTURE(std::to_underlying(error));
    stub_write_errors[tag.field(AuxField::consumed_weight)] = error;

    extrude_and_flush(30);
    step_tracker();
    CHECK(write_count == 1);
    CHECK_FALSE(tracker.is_tracking(tool(0)));
    CHECK(marlin_server::shown_warnings == Warnings { WarningType::OpenPrintTagCannotTrack });

    // Cannot track is sticky for the tag
    extrude_and_flush(20);
    step_tracker();
    CHECK(write_count == 1);
    CHECK(marlin_server::shown_warnings.size() == 1);

    // The report keeps offering the data read at init, minus the extrusion since, even though it is not stored on the tag.
    // Deliberate: Connect and the G-code compatibility check still get an estimate for the spool.
    const auto report = tracker.filament_report(tool(0));
    REQUIRE(report.has_value());
    CHECK(report->full_weight_g == full_weight_g);
    CHECK(report->remaining_weight_g == Catch::Approx(full_weight_g - (30 + 20) * full_weight_g / full_length_mm));
}

TEST_CASE("buddy::openprinttag::filament_usage_tracker consumed weight read errors") {
    reset_test_state();
    auto &tracker = filament_usage_tracker();
    const ToolTag tag = assign_tracked_tag(103);

    const auto error = GENERATE(Request::Error::not_implemented, Request::Error::write_protected);
    CAPTURE(std::to_underlying(error));
    stub_data[tag.field(AuxField::consumed_weight)] = error;

    extrude_and_flush(30);
    step_tracker();
    CHECK_FALSE(tracker.is_tracking(tool(0)));
    CHECK(marlin_server::shown_warnings == Warnings { WarningType::OpenPrintTagCannotTrack });
    CHECK(write_count == 0);
}

TEST_CASE("buddy::openprinttag::filament_usage_tracker failed write retries") {
    reset_test_state();
    auto &tracker = filament_usage_tracker();
    const ToolTag tag = assign_tracked_tag(130);
    const auto consumed_field = tag.field(AuxField::consumed_weight);

    stub_write_errors[consumed_field] = Request::Error::other;
    filament_tracker().extruded_distances[tool(0)] += 30;
    tracker.flush({ .tools = AllTools {}, .warn_on_failure = true });
    step_tracker();
    CHECK(tracker.is_tracking(tool(0)));
    CHECK(marlin_server::shown_warnings == Warnings { WarningType::OpenPrintTagUsageWriteFailed });
    CHECK_FALSE(stub_data.contains(consumed_field));

    // Retried on the next step without a flush; the interim extrusion is included and the success clears the warning
    stub_write_errors.erase(consumed_field);
    filament_tracker().extruded_distances[tool(0)] += 20;
    step_tracker();
    REQUIRE(stub_data.contains(consumed_field));
    CHECK(std::any_cast<float>(stub_data[consumed_field]) == Catch::Approx((30 + 20) * full_weight_g / full_length_mm));
    CHECK(marlin_server::cleared_warnings == Warnings { WarningType::OpenPrintTagUsageWriteFailed });
}
