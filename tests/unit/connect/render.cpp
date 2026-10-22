#include <render.hpp>
#include <transfers/monitor.hpp>

#include "mock_printer.h"

#include <option/has_ht_hotend.h>
#include <option/has_mmu2.h>
#include <option/has_spool_join.h>
#include <option/has_tool_mapping.h>
#include <option/has_toolchanger.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_message.hpp>

#include <array>
#include <cstring>
#include <string>
#include <string_view>
#include <sstream>

using std::nullopt;
using std::optional;
using std::string;
using std::string_view;
using std::stringstream;
using transfers::Monitor;
using namespace connect_client;
using namespace json;

namespace {

constexpr const char *print_file = "/usb/box.gco";
constexpr const char *rejected_event_printing = R"({"reason":"Job ID doesn't match","state":"PRINTING","command_id":11,"event":"REJECTED"})";
constexpr const char *rejected_event_idle = R"({"state":"IDLE","command_id":11,"event":"REJECTED"})";
constexpr const char *rejected_event_idle_no_job = R"({"reason":"No job in progress","state":"IDLE","command_id":11,"event":"REJECTED"})";

// Pins each configuration to the printer it stands for, independently of the counts the code under test reads
#if HAS_TOOLCHANGER()
static_assert(PhysicalToolIndex::count == 5 && VirtualToolIndex::count == 5);
#elif HAS_MMU2()
static_assert(PhysicalToolIndex::count == 1 && VirtualToolIndex::count == 5);
#else
static_assert(PhysicalToolIndex::count == 1 && VirtualToolIndex::count == 1);
#endif
// Same derivation as the firmware's build options
static_assert(HAS_TOOL_MAPPING() == (HAS_MMU2() || HAS_TOOLCHANGER()));
static_assert(HAS_SPOOL_JOIN() == (HAS_MMU2() || HAS_TOOLCHANGER()));

// The mock printer enables only the first head, the rest render as null
string other_heads() {
    string result;
    for (uint8_t i = 1; i < PhysicalToolIndex::count; i++) {
        result += ",\"" + std::to_string(i) + "\":null";
    }
    return result;
}

const string tool_count = std::to_string(PhysicalToolIndex::count);

// An MMU-capable printer reports the absent feeder in INFO
#if HAS_MMU2()
const string info_head_feeder = ",\"feeder\":null";
#else
const string info_head_feeder = "";
#endif

// The key is reported only where an HT hotend can exist
#if HAS_HT_HOTEND()
const string info_head_ht = ",\"nozzle_high_temp\":false";
#else
const string info_head_ht = "";
#endif

Printer::Params params_printing() {
    static SharedBuffer buffer;
    static optional<BorrowPaths> paths(*buffer.borrow());
    strcpy(paths->path(), print_file);
    strcpy(paths->name(), "box.gcode");
    Printer::Params params(paths);

    params.job_id = 42;
    params.has_job = true;
    params.progress_percent = 12;
    params.temp_bed = 65;
    params.physical_tools[PhysicalToolIndex::from_raw(0)].temp_nozzle = 200;
    params.target_bed = 70;
    params.physical_tools[PhysicalToolIndex::from_raw(0)].target_nozzle = 195;
    params.physical_tool_mask = 1;
    params.virtual_tool_mask = 1;
    params.virtual_tools[VirtualToolIndex::from_raw(0)].odometer_id = 1234;
    params.virtual_tools[VirtualToolIndex::from_raw(0)].odometer_e_mm = 5678;
    params.active_physical_tool = PhysicalToolIndex::from_raw(0);
    params.state = printer_state::DeviceState::Printing;

    return params;
};

/// Renders the action in chunks of @p chunk_size, calling @p between_chunks after each but the last
string render_chunked(const Printer &printer, const Action &action, size_t chunk_size, auto &&between_chunks) {
    Renderer renderer(RenderState(printer, action, nullopt));
    string output;
    while (true) {
        uint8_t buffer[1024];
        const auto [result, amount] = renderer.render(buffer, chunk_size);
        REQUIRE((result == JsonResult::Complete || result == JsonResult::Incomplete));
        output.append(reinterpret_cast<const char *>(buffer), amount);
        if (result == JsonResult::Complete) {
            return output;
        }
        between_chunks();
    }
}

#if HAS_TOOLCHANGER()
// All heads but 3 installed, head 2 picked; each head differs so a mixed-up index shows
Printer::Params params_toolchanger() {
    auto params = params_idle();
    params.physical_tool_mask = 0b10111;
    params.virtual_tool_mask = params.physical_tool_mask;
    params.active_physical_tool = PhysicalToolIndex::from_raw(2);
    for (const auto tool : PhysicalToolIndex::all()) {
        params.physical_tools[tool] = Printer::PhysicalToolInfo {
            .temp_nozzle = 20.0f + tool.to_raw(),
            .nozzle_diameter = 0.4f,
        };
    }
    auto &picked = params.physical_tools[PhysicalToolIndex::from_raw(2)];
    picked.target_nozzle = 215;
    picked.print_fan_rpm = 1500;
    picked.heatbreak_fan_rpm = 3000;
    params.physical_tools[PhysicalToolIndex::from_raw(1)].nozzle_diameter = 0.6f;
    params.physical_tools[PhysicalToolIndex::from_raw(1)].high_flow = true;
    params.physical_tools[PhysicalToolIndex::from_raw(4)].nozzle_diameter = 0.25f;
    params.physical_tools[PhysicalToolIndex::from_raw(4)].hardened = true;
    return params;
}
#endif

#if HAS_MMU2()
// The MMU on, slot 2 disabled, slot 1 loaded, a command in progress
Printer::Params params_mmu() {
    auto params = params_idle();
    params.tool_args.mmu_enabled = true;
    params.virtual_tool_mask = 0b11011;
    params.active_virtual_tool_mask = 0b00010;
    params.progress_code = 3;
    params.command_code = 'L';
    return params;
}
#endif

} // namespace

TEST_CASE("connect::Render", "[connect]") {
    string expected;
    optional<Printer::Params> params;
    Action action;
    optional<Monitor::Slot> transfer_slot = nullopt;
    optional<CommandId> background_command_id = nullopt;
    optional<FilamentTypeParameters> material = nullopt;

    SECTION("Telemetry - reduced") {
        params.emplace(params_printing());
        action = SendTelemetry { SendTelemetry::Mode::Reduced };
        // clang-format off
        expected = "{"
            "\"job_id\":42,"
            "\"time_printing\":0,"
            "\"time_remaining\":0,"
            "\"filament_change_in\":0,"
            "\"progress\":12,"
            "\"state\":\"PRINTING\""
        "}";
        // clang-format on
    }

    SECTION("Telemetry - printing") {
        params.emplace(params_printing());
        action = SendTelemetry { SendTelemetry::Mode::Full };
        // clang-format off
        expected = "{"
            "\"job_id\":42,"
            "\"time_printing\":0,"
            "\"time_remaining\":0,"
            "\"filament_change_in\":0,"
            "\"progress\":12,"
            "\"temp_bed\":65.0,"
            "\"target_bed\":70.0,"
            "\"speed\":0,"
            "\"flow\":0,"
            "\"chamber\":{\"temp\":0.0,\"target_temp\":0,\"fan_1_rpm\":0,\"fan_2_rpm\":0,\"fan_pwm_target\":-1,\"led_intensity\":0},"
            "\"axis_z\":0.00,"
            "\"tools\":{\"0\":{\"type\":\"FFF_PRINT_HEAD\",\"active\":true,\"nozzle_temp\":200.0,\"nozzle_target_temp\":195,\"heatbreak_fan_rpm\":0,\"print_fan_rpm\":0,\"consumed_weight\":null,\"odometer_id\":1234,\"odometer_e\":5678}" + other_heads() + "},"
            "\"state\":\"PRINTING\""
        "}";
        // clang-format on
    }

    SECTION("Telemetry - idle") {
        params.emplace(params_idle());
        action = SendTelemetry { SendTelemetry::Mode::Full };
        // clang-format off
        expected = "{"
            "\"temp_bed\":0.0,"
            "\"target_bed\":0.0,"
            "\"speed\":0,"
            "\"flow\":0,"
            "\"chamber\":{\"temp\":0.0,\"target_temp\":0,\"fan_1_rpm\":0,\"fan_2_rpm\":0,\"fan_pwm_target\":-1,\"led_intensity\":0},"
            "\"axis_x\":0.00,"
            "\"axis_y\":0.00,"
            "\"axis_z\":0.00,"
            "\"tools\":{\"0\":{\"type\":\"FFF_PRINT_HEAD\",\"active\":true,\"nozzle_temp\":0.0,\"nozzle_target_temp\":null,\"heatbreak_fan_rpm\":0,\"print_fan_rpm\":0,\"consumed_weight\":null,\"odometer_id\":0,\"odometer_e\":0}" + other_heads() + "},"
            "\"state\":\"IDLE\""
        "}";
        // clang-format on
    }

    SECTION("Telemetry - disabled head") {
        auto idle = params_idle();
        // No tool enabled, like the error printer reports
        idle.physical_tool_mask = 0;
        params.emplace(idle);
        action = SendTelemetry { SendTelemetry::Mode::Full };
        // clang-format off
        expected = "{"
            "\"temp_bed\":0.0,"
            "\"target_bed\":0.0,"
            "\"speed\":0,"
            "\"flow\":0,"
            "\"chamber\":{\"temp\":0.0,\"target_temp\":0,\"fan_1_rpm\":0,\"fan_2_rpm\":0,\"fan_pwm_target\":-1,\"led_intensity\":0},"
            "\"axis_x\":0.00,"
            "\"axis_y\":0.00,"
            "\"axis_z\":0.00,"
            "\"tools\":{\"0\":null" + other_heads() + "},"
            "\"state\":\"IDLE\""
        "}";
        // clang-format on
    }

    SECTION("Telemetry - no head picked") {
        auto idle = params_idle();
        idle.active_physical_tool = NoTool {};
        params.emplace(idle);
        action = SendTelemetry { SendTelemetry::Mode::Full };
        // clang-format off
        expected = "{"
            "\"temp_bed\":0.0,"
            "\"target_bed\":0.0,"
            "\"speed\":0,"
            "\"flow\":0,"
            "\"chamber\":{\"temp\":0.0,\"target_temp\":0,\"fan_1_rpm\":0,\"fan_2_rpm\":0,\"fan_pwm_target\":-1,\"led_intensity\":0},"
            "\"axis_x\":0.00,"
            "\"axis_y\":0.00,"
            "\"axis_z\":0.00,"
            "\"tools\":{\"0\":{\"type\":\"FFF_PRINT_HEAD\",\"active\":false,\"nozzle_temp\":0.0,\"nozzle_target_temp\":null,\"heatbreak_fan_rpm\":0,\"print_fan_rpm\":0,\"consumed_weight\":null,\"odometer_id\":0,\"odometer_e\":0}" + other_heads() + "},"
            "\"state\":\"IDLE\""
        "}";
        // clang-format on
    }

    SECTION("Telemetry - transferring") {
        params.emplace(params_idle());
        action = SendTelemetry { SendTelemetry::Mode::Full };
        transfer_slot = Monitor::instance.allocate(Monitor::Type::Connect, "/usb/whatever.gcode", 1024);
        REQUIRE(transfer_slot.has_value());
        auto id = Monitor::instance.id();
        REQUIRE(id.has_value());
        stringstream e;
        // clang-format off
        e << "{"
            "\"transfer_id\":" << (*id).to_uint32_t() << ","
            "\"transfer_transferred\":0,"
            "\"transfer_time_remaining\":0,"
            "\"transfer_progress\":0.0,"
            "\"temp_bed\":0.0,"
            "\"target_bed\":0.0,"
            "\"speed\":0,"
            "\"flow\":0,"
            "\"chamber\":{\"temp\":0.0,\"target_temp\":0,\"fan_1_rpm\":0,\"fan_2_rpm\":0,\"fan_pwm_target\":-1,\"led_intensity\":0},"
            "\"axis_x\":0.00,"
            "\"axis_y\":0.00,"
            "\"axis_z\":0.00,"
            "\"tools\":{\"0\":{\"type\":\"FFF_PRINT_HEAD\",\"active\":true,\"nozzle_temp\":0.0,\"nozzle_target_temp\":null,\"heatbreak_fan_rpm\":0,\"print_fan_rpm\":0,\"consumed_weight\":null,\"odometer_id\":0,\"odometer_e\":0}" + other_heads() + "},"
            "\"state\":\"IDLE\""
        "}";
        // clang-format on
        expected = e.str();
    }

    SECTION("Telemetry with background command") {
        params.emplace(params_idle());
        action = SendTelemetry { SendTelemetry::Mode::Full };
        background_command_id = 13;
        // clang-format off
        expected = "{"
            "\"temp_bed\":0.0,"
            "\"target_bed\":0.0,"
            "\"speed\":0,"
            "\"flow\":0,"
            "\"chamber\":{\"temp\":0.0,\"target_temp\":0,\"fan_1_rpm\":0,\"fan_2_rpm\":0,\"fan_pwm_target\":-1,\"led_intensity\":0},"
            "\"axis_x\":0.00,"
            "\"axis_y\":0.00,"
            "\"axis_z\":0.00,"
            "\"tools\":{\"0\":{\"type\":\"FFF_PRINT_HEAD\",\"active\":true,\"nozzle_temp\":0.0,\"nozzle_target_temp\":null,\"heatbreak_fan_rpm\":0,\"print_fan_rpm\":0,\"consumed_weight\":null,\"odometer_id\":0,\"odometer_e\":0}" + other_heads() + "},"
            "\"command_id\":13,"
            "\"state\":\"IDLE\""
        "}";
        // clang-format on
    }

    SECTION("Event - rejected") {
        action = Event {
            EventType::Rejected,
            11,
        };
        params.emplace(params_idle());
        expected = rejected_event_idle;
    }

    SECTION("Event - job info") {
        action = Event {
            EventType::JobInfo,
            11,
            42,
        };
        params.emplace(params_printing());
        // clang-format off
        expected = "{"
            "\"job_id\":42,"
            R"("data":{"state":"PRINTING","display_name":"box.gcode","path":"/usb/box.gco"},)"
            "\"state\":\"PRINTING\","
            "\"command_id\":11,"
            "\"event\":\"JOB_INFO\""
        "}";
        // clang-format on
    }

    SECTION("Even - job info not printing") {
        action = Event {
            EventType::JobInfo,
            11,
            42,
        };
        params.emplace(params_idle());
        expected = rejected_event_idle_no_job;
    }

    SECTION("Even - job info - invalid job ID") {
        action = Event {
            EventType::JobInfo,
            11,
            13,
        };
        params.emplace(params_printing());
        expected = rejected_event_printing;
    }

    SECTION("Even - job info - old job ID FINISHED") {
        action = Event {
            EventType::JobInfo,
            11,
            41,
        };
        params.emplace(params_printing());
        // clang-format off
        expected = "{"
            "\"job_id\":42,"
            R"("data":{"state":"FIN_OK"},)"
            "\"state\":\"PRINTING\","
            "\"command_id\":11,"
            "\"event\":\"JOB_INFO\""
        "}";
        // clang-format on
    }

    SECTION("Even - job info - old job ID ABORTED") {
        action = Event {
            EventType::JobInfo,
            11,
            40,
        };
        params.emplace(params_idle());
        // clang-format off
        expected = "{"
            R"("data":{"state":"FIN_STOPPED"},)"
            "\"state\":\"IDLE\","
            "\"command_id\":11,"
            "\"event\":\"JOB_INFO\""
        "}";
        // clang-format on
    }

    SECTION("Event - info") {
        action = Event {
            EventType::Info,
            11,
        };
        params.emplace(params_idle());

        // clang-format off
        expected = "{"
            "\"data\":{"
                "\"firmware\":\"TST-1234\","
                "\"printer_type\":\"2.3.0\","
                "\"sn\":\"FAKE-1234\","
                "\"appendix\":false,"
                "\"fingerprint\":\"DEADBEEF\","
                "\"transfer_paused\":true,"
                "\"storages\":[],"
                "\"network_info\":{\"hostname\":\"\"},"
                "\"tools\":{"
                    "\"0\":{"
                        "\"type\":\"FFF_PRINT_HEAD\","
                        "\"features\":{"
                            "\"nozzle_diameter\":0.40,"
                            "\"nozzle_hardened\":false,"
                            "\"nozzle_high_flow\":false" + info_head_ht +
                        "}" + info_head_feeder + ","
                        "\"material_package_instance\":null"
                    "}" + other_heads() +
                "},"
                "\"addon_power\":false,"
                "\"tool_count\":" + tool_count +
            "},"
            "\"state\":\"IDLE\","
            "\"command_id\":11,"
            "\"event\":\"INFO\""
        "}";
        // clang-format on
    }

#if HAS_HT_HOTEND()
    SECTION("Event - info - HT hotend") {
        action = Event {
            EventType::Info,
            11,
        };
        params.emplace(params_idle());
        params->physical_tools[PhysicalToolIndex::from_raw(0)].high_temp = true;

        // clang-format off
        expected = "{"
            "\"data\":{"
                "\"firmware\":\"TST-1234\","
                "\"printer_type\":\"2.3.0\","
                "\"sn\":\"FAKE-1234\","
                "\"appendix\":false,"
                "\"fingerprint\":\"DEADBEEF\","
                "\"transfer_paused\":true,"
                "\"storages\":[],"
                "\"network_info\":{\"hostname\":\"\"},"
                "\"tools\":{"
                    "\"0\":{"
                        "\"type\":\"FFF_PRINT_HEAD\","
                        "\"features\":{"
                            "\"nozzle_diameter\":0.40,"
                            "\"nozzle_hardened\":false,"
                            "\"nozzle_high_flow\":false,"
                            "\"nozzle_high_temp\":true"
                        "}" + info_head_feeder + ","
                        "\"material_package_instance\":null"
                    "}" + other_heads() +
                "},"
                "\"addon_power\":false,"
                "\"tool_count\":" + tool_count +
            "},"
            "\"state\":\"IDLE\","
            "\"command_id\":11,"
            "\"event\":\"INFO\""
        "}";
        // clang-format on
    }
#endif

    SECTION("Event - info - disabled head") {
        action = Event {
            EventType::Info,
            11,
        };
        auto idle = params_idle();
        // No tool enabled, like the error printer reports
        idle.physical_tool_mask = 0;
        params.emplace(idle);

        // clang-format off
        expected = "{"
            "\"data\":{"
                "\"firmware\":\"TST-1234\","
                "\"printer_type\":\"2.3.0\","
                "\"sn\":\"FAKE-1234\","
                "\"appendix\":false,"
                "\"fingerprint\":\"DEADBEEF\","
                "\"transfer_paused\":true,"
                "\"storages\":[],"
                "\"network_info\":{\"hostname\":\"\"},"
                "\"tools\":{"
                    "\"0\":null" + other_heads() +
                "},"
                "\"addon_power\":false,"
                "\"tool_count\":" + tool_count +
            "},"
            "\"state\":\"IDLE\","
            "\"command_id\":11,"
            "\"event\":\"INFO\""
        "}";
        // clang-format on
    }

    SECTION("Event - info - material") {
        action = Event {
            EventType::Info,
            11,
        };
        params.emplace(params_idle());
        material = FilamentTypeParameters {
            .name = "PETG",
            .nozzle_temperature = 230,
            .nozzle_preheat_temperature = 170,
            .heatbed_temperature = 90,
            .is_abrasive = true,
        };

        // clang-format off
        expected = "{"
            "\"data\":{"
                "\"firmware\":\"TST-1234\","
                "\"printer_type\":\"2.3.0\","
                "\"sn\":\"FAKE-1234\","
                "\"appendix\":false,"
                "\"fingerprint\":\"DEADBEEF\","
                "\"transfer_paused\":true,"
                "\"storages\":[],"
                "\"network_info\":{\"hostname\":\"\"},"
                "\"tools\":{"
                    "\"0\":{"
                        "\"type\":\"FFF_PRINT_HEAD\","
                        "\"features\":{"
                            "\"nozzle_diameter\":0.40,"
                            "\"nozzle_hardened\":false,"
                            "\"nozzle_high_flow\":false" + info_head_ht +
                        "}" + info_head_feeder + ","
                        "\"material_package_instance\":{"
                            "\"class\":\"FFF\","
                            "\"package\":{"
                                "\"class\":\"FFF\","
                                "\"material\":{"
                                    "\"class\":\"FFF\","
                                    "\"abbreviation\":\"PETG\","
                                    "\"tags\":[\"abrasive\"],"
                                    "\"properties\":{"
                                        "\"min_print_temperature\":230,"
                                        "\"max_print_temperature\":230,"
                                        "\"preheat_temperature\":170,"
                                        "\"min_bed_temperature\":90,"
                                        "\"max_bed_temperature\":90"
                                    "}"
                                "}"
                            "}"
                        "}"
                    "}" + other_heads() +
                "},"
                "\"addon_power\":false,"
                "\"tool_count\":" + tool_count +
            "},"
            "\"state\":\"IDLE\","
            "\"command_id\":11,"
            "\"event\":\"INFO\""
        "}";
        // clang-format on
    }

    SECTION("Event - info - material with color") {
        action = Event {
            EventType::Info,
            11,
        };
        params.emplace(params_idle());
        material = FilamentTypeParameters {
            .name = "FLEX",
            .color = Color::from_rgb(0x12, 0xab, 0xef),
            .nozzle_temperature = 240,
            .nozzle_preheat_temperature = 170,
            .heatbed_temperature = 50,
        };

        // clang-format off
        expected = "{"
            "\"data\":{"
                "\"firmware\":\"TST-1234\","
                "\"printer_type\":\"2.3.0\","
                "\"sn\":\"FAKE-1234\","
                "\"appendix\":false,"
                "\"fingerprint\":\"DEADBEEF\","
                "\"transfer_paused\":true,"
                "\"storages\":[],"
                "\"network_info\":{\"hostname\":\"\"},"
                "\"tools\":{"
                    "\"0\":{"
                        "\"type\":\"FFF_PRINT_HEAD\","
                        "\"features\":{"
                            "\"nozzle_diameter\":0.40,"
                            "\"nozzle_hardened\":false,"
                            "\"nozzle_high_flow\":false" + info_head_ht +
                        "}" + info_head_feeder + ","
                        "\"material_package_instance\":{"
                            "\"class\":\"FFF\","
                            "\"package\":{"
                                "\"class\":\"FFF\","
                                "\"material\":{"
                                    "\"class\":\"FFF\","
                                    "\"abbreviation\":\"FLEX\","
                                    "\"primary_color\":{\"color_rgba\":\"#12abef\"},"
                                    "\"tags\":[],"
                                    "\"properties\":{"
                                        "\"min_print_temperature\":240,"
                                        "\"max_print_temperature\":240,"
                                        "\"preheat_temperature\":170,"
                                        "\"min_bed_temperature\":50,"
                                        "\"max_bed_temperature\":50"
                                    "}"
                                "}"
                            "}"
                        "}"
                    "}" + other_heads() +
                "},"
                "\"addon_power\":false,"
                "\"tool_count\":" + tool_count +
            "},"
            "\"state\":\"IDLE\","
            "\"command_id\":11,"
            "\"event\":\"INFO\""
        "}";
        // clang-format on
    }

#if HAS_TOOLCHANGER()
    SECTION("Telemetry - several heads") {
        params.emplace(params_toolchanger());
        action = SendTelemetry { SendTelemetry::Mode::Full };
        // clang-format off
        expected = "{"
            "\"temp_bed\":0.0,"
            "\"target_bed\":0.0,"
            "\"speed\":0,"
            "\"flow\":0,"
            "\"chamber\":{\"temp\":0.0,\"target_temp\":0,\"fan_1_rpm\":0,\"fan_2_rpm\":0,\"fan_pwm_target\":-1,\"led_intensity\":0},"
            "\"axis_x\":0.00,"
            "\"axis_y\":0.00,"
            "\"axis_z\":0.00,"
            "\"tools\":{"
                "\"0\":{\"type\":\"FFF_PRINT_HEAD\",\"active\":false,\"nozzle_temp\":20.0,\"nozzle_target_temp\":null,\"heatbreak_fan_rpm\":0,\"print_fan_rpm\":0,\"consumed_weight\":null,\"odometer_id\":0,\"odometer_e\":0},"
                "\"1\":{\"type\":\"FFF_PRINT_HEAD\",\"active\":false,\"nozzle_temp\":21.0,\"nozzle_target_temp\":null,\"heatbreak_fan_rpm\":0,\"print_fan_rpm\":0,\"consumed_weight\":null,\"odometer_id\":0,\"odometer_e\":0},"
                "\"2\":{\"type\":\"FFF_PRINT_HEAD\",\"active\":true,\"nozzle_temp\":22.0,\"nozzle_target_temp\":215,\"heatbreak_fan_rpm\":3000,\"print_fan_rpm\":1500,\"consumed_weight\":null,\"odometer_id\":0,\"odometer_e\":0},"
                "\"3\":null,"
                "\"4\":{\"type\":\"FFF_PRINT_HEAD\",\"active\":false,\"nozzle_temp\":24.0,\"nozzle_target_temp\":null,\"heatbreak_fan_rpm\":0,\"print_fan_rpm\":0,\"consumed_weight\":null,\"odometer_id\":0,\"odometer_e\":0}"
            "},"
            "\"state\":\"IDLE\""
        "}";
        // clang-format on
    }

    SECTION("Event - info - several heads") {
        action = Event {
            EventType::Info,
            11,
        };
        params.emplace(params_toolchanger());

        // clang-format off
        expected = "{"
            "\"data\":{"
                "\"firmware\":\"TST-1234\","
                "\"printer_type\":\"2.3.0\","
                "\"sn\":\"FAKE-1234\","
                "\"appendix\":false,"
                "\"fingerprint\":\"DEADBEEF\","
                "\"transfer_paused\":true,"
                "\"storages\":[],"
                "\"network_info\":{\"hostname\":\"\"},"
                "\"tools\":{"
                    "\"0\":{\"type\":\"FFF_PRINT_HEAD\",\"features\":{\"nozzle_diameter\":0.40,\"nozzle_hardened\":false,\"nozzle_high_flow\":false},\"material_package_instance\":null},"
                    "\"1\":{\"type\":\"FFF_PRINT_HEAD\",\"features\":{\"nozzle_diameter\":0.60,\"nozzle_hardened\":false,\"nozzle_high_flow\":true},\"material_package_instance\":null},"
                    "\"2\":{\"type\":\"FFF_PRINT_HEAD\",\"features\":{\"nozzle_diameter\":0.40,\"nozzle_hardened\":false,\"nozzle_high_flow\":false},\"material_package_instance\":null},"
                    "\"3\":null,"
                    "\"4\":{\"type\":\"FFF_PRINT_HEAD\",\"features\":{\"nozzle_diameter\":0.25,\"nozzle_hardened\":true,\"nozzle_high_flow\":false},\"material_package_instance\":null}"
                "},"
                "\"addon_power\":false,"
                "\"tool_count\":5"
            "},"
            "\"state\":\"IDLE\","
            "\"command_id\":11,"
            "\"event\":\"INFO\""
        "}";
        // clang-format on
    }
#endif

#if HAS_MMU2()
    SECTION("Telemetry - MMU") {
        params.emplace(params_mmu());
        action = SendTelemetry { SendTelemetry::Mode::Full };
        // clang-format off
        expected = "{"
            "\"temp_bed\":0.0,"
            "\"target_bed\":0.0,"
            "\"speed\":0,"
            "\"flow\":0,"
            "\"chamber\":{\"temp\":0.0,\"target_temp\":0,\"fan_1_rpm\":0,\"fan_2_rpm\":0,\"fan_pwm_target\":-1,\"led_intensity\":0},"
            "\"axis_x\":0.00,"
            "\"axis_y\":0.00,"
            "\"axis_z\":0.00,"
            "\"tools\":{"
                "\"0\":{\"type\":\"FFF_PRINT_HEAD\",\"active\":true,\"nozzle_temp\":0.0,\"nozzle_target_temp\":null,\"heatbreak_fan_rpm\":0,\"print_fan_rpm\":0,\"feeder\":{\"mmu_progress_code\":3,\"mmu_command_in_progress\":\"L\"}},"
                "\"0.0\":{\"active\":false,\"type\":\"FFF_FEEDER_SLOT\",\"consumed_weight\":null,\"odometer_id\":0,\"odometer_e\":0},"
                "\"0.1\":{\"active\":true,\"type\":\"FFF_FEEDER_SLOT\",\"consumed_weight\":null,\"odometer_id\":0,\"odometer_e\":0},"
                "\"0.2\":null,"
                "\"0.3\":{\"active\":false,\"type\":\"FFF_FEEDER_SLOT\",\"consumed_weight\":null,\"odometer_id\":0,\"odometer_e\":0},"
                "\"0.4\":{\"active\":false,\"type\":\"FFF_FEEDER_SLOT\",\"consumed_weight\":null,\"odometer_id\":0,\"odometer_e\":0}"
            "},"
            "\"state\":\"IDLE\""
        "}";
        // clang-format on
    }

    SECTION("Event - info - MMU") {
        action = Event {
            EventType::Info,
            11,
        };
        params.emplace(params_mmu());

        // clang-format off
        expected = "{"
            "\"data\":{"
                "\"firmware\":\"TST-1234\","
                "\"printer_type\":\"2.3.0\","
                "\"sn\":\"FAKE-1234\","
                "\"appendix\":false,"
                "\"fingerprint\":\"DEADBEEF\","
                "\"transfer_paused\":true,"
                "\"storages\":[],"
                "\"network_info\":{\"hostname\":\"\"},"
                "\"tools\":{"
                    "\"0\":{"
                        "\"type\":\"FFF_PRINT_HEAD\","
                        "\"features\":{\"nozzle_diameter\":0.40,\"nozzle_hardened\":false,\"nozzle_high_flow\":false" + info_head_ht + "},"
                        "\"feeder\":{\"type\":\"MMU\",\"model\":\"MMU3\",\"base_model\":\"MMU3\",\"slot_count\":5}"
                    "},"
                    "\"0.0\":{\"type\":\"FFF_FEEDER_SLOT\",\"material_package_instance\":null},"
                    "\"0.1\":{\"type\":\"FFF_FEEDER_SLOT\",\"material_package_instance\":null},"
                    "\"0.2\":null,"
                    "\"0.3\":{\"type\":\"FFF_FEEDER_SLOT\",\"material_package_instance\":null},"
                    "\"0.4\":{\"type\":\"FFF_FEEDER_SLOT\",\"material_package_instance\":null}"
                "},"
                "\"addon_power\":false,"
                "\"tool_count\":1"
            "},"
            "\"state\":\"IDLE\","
            "\"command_id\":11,"
            "\"event\":\"INFO\""
        "}";
        // clang-format on
    }
#endif

    SECTION("Event - transfer info, no transfer") {
        action = Event {
            EventType::TransferInfo,
            11,
        };
        params.emplace(params_idle());
        // clang-format off
        expected = "{"
            "\"data\":{"
                "\"type\":\"NO_TRANSFER\""
            "},"
            "\"state\":\"IDLE\","
            "\"command_id\":11,"
            "\"event\":\"TRANSFER_INFO\""
        "}";
        // clang-format on
    }

    SECTION("Event - transfer info") {
        action = Event {
            EventType::TransferInfo,
            11,
        };
        params.emplace(params_idle());
        transfer_slot = Monitor::instance.allocate(Monitor::Type::Connect, "/usb/whatever.gcode", 1024);
        REQUIRE(transfer_slot.has_value());
        auto id = Monitor::instance.id();
        REQUIRE(id.has_value());
        stringstream e;
        // clang-format off
        e << "{"
            "\"data\":{"
                "\"size\":1024,"
                "\"transferred\":0,"
                "\"progress\":0.0,"
                "\"time_remaining\":0,"
                "\"time_transferring\":0,"
                "\"path\":\"/usb/whatever.gcode\","
                "\"type\":\"FROM_CONNECT\""
            "},"
            "\"state\":\"IDLE\","
            "\"command_id\":11,"
            "\"transfer_id\":" << (*id).to_uint32_t() << ","
            "\"event\":\"TRANSFER_INFO\""
        "}";
        // clang-format on
        expected = e.str();
    }

    SECTION("Event - rejected with transfer") {
        action = Event {
            EventType::Rejected,
            11,
        };
        params.emplace(params_idle());
        transfer_slot = Monitor::instance.allocate(Monitor::Type::Connect, "/usb/whatever.gcode", 1024);
        auto id = Monitor::instance.id();
        REQUIRE(id.has_value());
        stringstream e;
        // clang-format off
        e << "{"
            "\"state\":\"IDLE\","
            "\"command_id\":11,"
            "\"transfer_id\":" << (*id).to_uint32_t() << ","
            "\"event\":\"REJECTED\""
        "}";
        // clang-format on
        expected = e.str();
    }
    // if nullptr passed instead of a path, the resulting
    // response should omit the path param.
    SECTION("Event - transfer info no upload path") {
        action = Event {
            EventType::TransferInfo,
            11,
        };
        params.emplace(params_idle());
        transfer_slot = Monitor::instance.allocate(Monitor::Type::Connect, nullptr, 1024);
        REQUIRE(transfer_slot.has_value());
        auto id = Monitor::instance.id();
        REQUIRE(id.has_value());
        stringstream e;
        // clang-format off
        e << "{"
            "\"data\":{"
                "\"size\":1024,"
                "\"transferred\":0,"
                "\"progress\":0.0,"
                "\"time_remaining\":0,"
                "\"time_transferring\":0,"
                "\"type\":\"FROM_CONNECT\""
            "},"
            "\"state\":\"IDLE\","
            "\"command_id\":11,"
            "\"transfer_id\":" << (*id).to_uint32_t() << ","
            "\"event\":\"TRANSFER_INFO\""
        "}";
        // clang-format on
        expected = e.str();
    }

    SECTION("Event - state changed with dialog") {
        action = Event {
            EventType::StateChanged,
            11
        };
        params.emplace(params_dialog());
        // clang-format off
        expected = "{"
            "\"data\":{"
                "\"code\":\"00000\","
                "\"buttons\":[\"Yes\",\"No\"]"
            "},"
            "\"dialog_id\":42,"
            "\"state\":\"ATTENTION\","
            "\"command_id\":11,"
            "\"event\":\"STATE_CHANGED\""
        "}";
        // clang-format on
    }

    MockPrinter printer(params.value());
    printer.loaded_material = material;
    RenderState state(printer, action, background_command_id);
    Renderer renderer(std::move(state));
    uint8_t buffer[1024];
    const auto [result, amount] = renderer.render(buffer, sizeof buffer);

    REQUIRE(result == JsonResult::Complete);

    const uint8_t *b = buffer;
    string_view output(reinterpret_cast<const char *>(b), amount);
    REQUIRE(output == expected);
}

TEST_CASE("connect::Render - tool set and active tool are sampled once per response", "[connect]") {
    Action action;
    SECTION("Telemetry") {
        action = SendTelemetry { SendTelemetry::Mode::Full };
    }
    SECTION("Info") {
        action = Event { EventType::Info, 11 };
    }

#if HAS_TOOLCHANGER()
    auto params = params_toolchanger();
#else
    auto params = params_idle();
#endif
    MockPrinter printer(params);

    const auto set_tools = [&](bool changed) {
        using ActiveTool = decltype(params.active_physical_tool);
        params.active_physical_tool = changed ? ActiveTool(NoTool {}) : PhysicalToolIndex::from_raw(HAS_TOOLCHANGER() ? 2 : 0);
#if HAS_TOOLCHANGER()
        params.physical_tool_mask = changed ? 0b01001 : 0b10111;
        params.virtual_tool_mask = params.physical_tool_mask;
#elif HAS_MMU2()
        // The head stays, the MMU switches; with it on, the head carries the feeder
        params.tool_args.mmu_enabled = changed;
        params.virtual_tool_mask = changed ? 0b11011 : 1;
        params.active_virtual_tool_mask = changed ? 0b00010 : 0;
#else
        params.physical_tool_mask = changed ? 0 : 1;
#endif
    };

    const auto render_as = [&](bool changed) {
        set_tools(changed);
        return render_chunked(printer, action, 1024, [] {});
    };
    const std::array<string, 2> in_one_go = { render_as(false), render_as(true) };
    REQUIRE(in_one_go[0] != in_one_go[1]);

    // The tools change after every chunk, starting from either tool set; the chunk sizes move the change points
    // across the whole message, the tool loops included. The smallest chunk still fits the longest field.
    for (const bool start : { false, true }) {
        for (size_t chunk_size = 40; chunk_size <= 256; chunk_size++) {
            CAPTURE(start, chunk_size);
            set_tools(start);
            bool changed = start;
            const string chunked = render_chunked(printer, action, chunk_size, [&] {
                changed = !changed;
                set_tools(changed);
            });
            REQUIRE(chunked == in_one_go[start]);
        }
    }
}

TEST_CASE("connect::Render - the material is sampled once per tool", "[connect]") {
    const Action action = Event { EventType::Info, 11 };
    const auto params = params_idle();
    MockPrinter printer(params);

    const FilamentTypeParameters pla {
        .name = "PLA",
        .nozzle_temperature = 215,
        .heatbed_temperature = 60,
    };
    const FilamentTypeParameters asa {
        .name = "ASA",
        .color = Color::from_rgb(0xff, 0, 0),
        .nozzle_temperature = 260,
        .heatbed_temperature = 100,
        .is_abrasive = true,
    };

    printer.loaded_material = pla;
    const string with_pla = render_chunked(printer, action, 1024, [] {});
    printer.loaded_material = asa;
    const string with_asa = render_chunked(printer, action, 1024, [] {});
    REQUIRE(with_pla != with_asa);

    // The test printer enables a single tool. Swapping its material after every chunk, at every possible place in the
    // message, must still give the whole message of one of the two materials, never a mix of both.
    for (size_t chunk_size = 40; chunk_size <= 256; chunk_size++) {
        CAPTURE(chunk_size);
        printer.loaded_material = pla;
        const string chunked = render_chunked(printer, action, chunk_size, [&] {
            printer.loaded_material = printer.loaded_material->is_abrasive ? pla : asa;
        });
        REQUIRE((chunked == with_pla || chunked == with_asa));
    }
}
