#define JSMN_STATIC
#define JSMN_STRICT
#include <jsmn.h>
#undef JSMN_STATIC
#undef JSMN_STRICT

#include <render.hpp>
#include <gcode_reader_plaintext.hpp>
#include <transfers/monitor.hpp>

#include "mock_printer.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_message.hpp>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <deque>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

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

class ThumbnailDataReader final : public AbstractByteReader {
private:
    std::vector<std::byte> data;
    size_t pos = 0;

public:
    explicit ThumbnailDataReader(string_view source) {
        data.reserve(source.size());
        for (const unsigned char c : source) {
            data.push_back(static_cast<std::byte>(c));
        }
    }

    WritableBytes read(WritableBytes buffer) override {
        const size_t amount = std::min(buffer.size(), data.size() - pos);
        memcpy(buffer.data(), data.data() + pos, amount);
        pos += amount;
        return buffer.subspan(0, amount);
    }
};

class ScriptedThumbnailReader final : public AbstractByteReader {
private:
    std::vector<string> chunks;
    size_t next_chunk = 0;
    bool terminal_read = false;
    bool read_after_terminal = false;

public:
    explicit ScriptedThumbnailReader(std::vector<string> chunks_)
        : chunks(std::move(chunks_)) {}

    WritableBytes read(WritableBytes buffer) override {
        if (terminal_read) {
            read_after_terminal = true;
            return buffer.subspan(0, 0);
        }
        if (next_chunk == chunks.size()) {
            terminal_read = true;
            return buffer.subspan(0, 0);
        }

        const string &chunk = chunks[next_chunk++];
        if (chunk.size() > buffer.size()) {
            terminal_read = true;
            return buffer.subspan(0, 0);
        }
        memcpy(buffer.data(), chunk.data(), chunk.size());
        terminal_read = chunk.size() < buffer.size();
        return buffer.subspan(0, chunk.size());
    }

    bool tried_read_after_terminal() const {
        return read_after_terminal;
    }
};

class PreviewReader final : public GcodeReaderCommon {
private:
    ThumbnailDataReader thumbnail;
    AbstractByteReader *thumbnail_source;

public:
    explicit PreviewReader(string_view thumbnail_data)
        : thumbnail(thumbnail_data)
        , thumbnail_source(&thumbnail) {}

    explicit PreviewReader(AbstractByteReader &thumbnail_reader)
        : thumbnail("")
        , thumbnail_source(&thumbnail_reader) {}

    bool stream_metadata_start(const Index * = nullptr) override {
        return false;
    }

    Result_t stream_gcode_start(uint32_t = 0, bool = false, const Index * = nullptr) override {
        return Result_t::RESULT_ERROR;
    }

    AbstractByteReader *stream_thumbnail_start(uint16_t, uint16_t, ImgType, bool = false) override {
        return thumbnail_source;
    }

    Result_t stream_get_line(GcodeBuffer &, Continuations) override {
        return Result_t::RESULT_ERROR;
    }

    uint32_t get_gcode_stream_size_estimate() override {
        return 0;
    }

    uint32_t get_gcode_stream_size() override {
        return 0;
    }

    StreamRestoreInfo get_restore_info() override {
        return {};
    }

    void set_restore_info(const StreamRestoreInfo &) override {}

    bool valid_for_print(bool) override {
        return false;
    }
};

class MetadataReader final : public GcodeReaderCommon {
private:
    string source;
    std::deque<char> data;
    bool plaintext = true;

    Result_t getc_impl(char &out) {
        if (data.empty()) {
            return Result_t::RESULT_EOF;
        }
        out = data.front();
        data.pop_front();
        return Result_t::RESULT_OK;
    }

    void rewind() {
        data.assign(source.begin(), source.end());
    }

public:
    explicit MetadataReader(string source_, bool plaintext_ = true)
        : source(std::move(source_))
        , plaintext(plaintext_) {
        ptr_stream_getc = static_cast<stream_getc_type>(&MetadataReader::getc_impl);
    }

    bool stream_metadata_start(const Index * = nullptr) override {
        rewind();
        return true;
    }

    Result_t stream_gcode_start(uint32_t = 0, bool = false, const Index * = nullptr) override {
        rewind();
        return Result_t::RESULT_OK;
    }

    AbstractByteReader *stream_thumbnail_start(uint16_t, uint16_t, ImgType, bool = false) override {
        return nullptr;
    }

    Result_t stream_get_line(GcodeBuffer &buffer, Continuations continuations) override {
        return stream_get_line_common(buffer, continuations);
    }

    bool is_plaintext() const override {
        return plaintext;
    }

    uint32_t get_gcode_stream_size_estimate() override {
        return source.size();
    }

    uint32_t get_gcode_stream_size() override {
        return source.size();
    }

    StreamRestoreInfo get_restore_info() override {
        return {};
    }

    void set_restore_info(const StreamRestoreInfo &) override {}

    bool valid_for_print(bool) override {
        return true;
    }
};

class ChunkedMetadataReader final : public GcodeReaderCommon {
private:
    std::vector<std::pair<string, bool>> chunks;
    size_t next_chunk = 0;

public:
    explicit ChunkedMetadataReader(std::vector<std::pair<string, bool>> chunks_)
        : chunks(std::move(chunks_)) {}

    bool stream_metadata_start(const Index * = nullptr) override {
        next_chunk = 0;
        return true;
    }

    Result_t stream_gcode_start(uint32_t = 0, bool = false, const Index * = nullptr) override {
        return Result_t::RESULT_OK;
    }

    AbstractByteReader *stream_thumbnail_start(uint16_t, uint16_t, ImgType, bool = false) override {
        return nullptr;
    }

    Result_t stream_get_line(GcodeBuffer &buffer, Continuations) override {
        if (next_chunk == chunks.size()) {
            return Result_t::RESULT_EOF;
        }

        const auto &[chunk, complete] = chunks[next_chunk++];
        buffer.line_starts_physical_line = buffer.line_complete;
        buffer.line_has_only_whitespace_prefix = false;
        buffer.metadata_boundary_before_line = false;
        if (chunk.size() > buffer.buffer.size()) {
            return Result_t::RESULT_ERROR;
        }
        buffer.line.begin = begin(buffer.buffer);
        buffer.line.end = buffer.line.begin + chunk.size();
        std::copy(chunk.begin(), chunk.end(), buffer.line.begin);
        if (chunk.size() < buffer.buffer.size()) {
            *buffer.line.end = '\0';
        }
        buffer.line_complete = complete;
        return Result_t::RESULT_OK;
    }

    bool is_plaintext() const override {
        return true;
    }

    uint32_t get_gcode_stream_size_estimate() override {
        return 0;
    }

    uint32_t get_gcode_stream_size() override {
        return 0;
    }

    StreamRestoreInfo get_restore_info() override {
        return {};
    }

    void set_restore_info(const StreamRestoreInfo &) override {}

    bool valid_for_print(bool) override {
        return true;
    }
};

string render_metadata(IGcodeReader &reader, size_t chunk_size) {
    GcodeMetaRenderer renderer(&reader);
    string output;

    while (true) {
        uint8_t buffer[1024];
        const auto [result, amount] = renderer.render(buffer, chunk_size);
        REQUIRE(amount <= chunk_size);
        REQUIRE((result == JsonResult::Complete || result == JsonResult::Incomplete));
        output.append(reinterpret_cast<const char *>(buffer), amount);
        if (result == JsonResult::Complete) {
            return output;
        }
        REQUIRE(amount > 0);
    }
}

string render_metadata(const string &metadata, size_t chunk_size) {
    MetadataReader reader(metadata);
    return render_metadata(reader, chunk_size);
}

string render_preview(IGcodeReader &reader, size_t chunk_size) {
    PreviewRenderer renderer(&reader);
    string output;

    while (true) {
        uint8_t buffer[64];
        const auto [result, amount] = renderer.render(buffer, chunk_size);
        REQUIRE(amount <= chunk_size);
        REQUIRE((result == JsonResult::Complete || result == JsonResult::Incomplete));
        output.append(reinterpret_cast<const char *>(buffer), amount);
        if (result == JsonResult::Complete) {
            return output;
        }
        REQUIRE(amount > 0);
    }
}

string render_preview(string_view thumbnail_data, size_t chunk_size) {
    PreviewReader reader(thumbnail_data);
    return render_preview(reader, chunk_size);
}

bool is_json_object_with_fields(const string &document, size_t field_count) {
    jsmn_parser parser;
    jsmntok_t tokens[32];
    jsmn_init(&parser);
    const int token_count = jsmn_parse(&parser, document.c_str(), document.size(), tokens, sizeof(tokens) / sizeof(tokens[0]));
    return token_count > 0
        && tokens[0].type == JSMN_OBJECT
        && tokens[0].start == 0
        && tokens[0].end == static_cast<int>(document.size())
        && tokens[0].size == static_cast<int>(field_count);
}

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
            "\"tools\":{\"0\":{\"type\":\"FFF_PRINT_HEAD\",\"active\":true,\"nozzle_temp\":200.0,\"nozzle_target_temp\":195,\"heatbreak_fan_rpm\":0,\"print_fan_rpm\":0,\"consumed_weight\":null,\"odometer_id\":1234,\"odometer_e\":5678}},"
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
            "\"tools\":{\"0\":{\"type\":\"FFF_PRINT_HEAD\",\"active\":true,\"nozzle_temp\":0.0,\"nozzle_target_temp\":null,\"heatbreak_fan_rpm\":0,\"print_fan_rpm\":0,\"consumed_weight\":null,\"odometer_id\":0,\"odometer_e\":0}},"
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
            "\"tools\":{\"0\":null},"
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
            "\"tools\":{\"0\":{\"type\":\"FFF_PRINT_HEAD\",\"active\":false,\"nozzle_temp\":0.0,\"nozzle_target_temp\":null,\"heatbreak_fan_rpm\":0,\"print_fan_rpm\":0,\"consumed_weight\":null,\"odometer_id\":0,\"odometer_e\":0}},"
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
            "\"tools\":{\"0\":{\"type\":\"FFF_PRINT_HEAD\",\"active\":true,\"nozzle_temp\":0.0,\"nozzle_target_temp\":null,\"heatbreak_fan_rpm\":0,\"print_fan_rpm\":0,\"consumed_weight\":null,\"odometer_id\":0,\"odometer_e\":0}},"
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
            "\"tools\":{\"0\":{\"type\":\"FFF_PRINT_HEAD\",\"active\":true,\"nozzle_temp\":0.0,\"nozzle_target_temp\":null,\"heatbreak_fan_rpm\":0,\"print_fan_rpm\":0,\"consumed_weight\":null,\"odometer_id\":0,\"odometer_e\":0}},"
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
                            "\"nozzle_high_flow\":false"
                        "},"
                        "\"feeder\":null,"
                        "\"material_package_instance\":null"
                    "}"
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
                    "\"0\":null"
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
                            "\"nozzle_high_flow\":false"
                        "},"
                        "\"feeder\":null,"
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
                    "}"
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
                            "\"nozzle_high_flow\":false"
                        "},"
                        "\"feeder\":null,"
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
                    "}"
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

    auto params = params_idle();
    MockPrinter printer(params);

    const string in_one_go = render_chunked(printer, action, 1024, [] {});

    // The tools change after every chunk; the chunk sizes move the change points across the whole message,
    // the tool loops included. The smallest chunk still fits the longest field.
    for (size_t chunk_size = 40; chunk_size <= 256; chunk_size++) {
        CAPTURE(chunk_size);
        params.physical_tool_mask = 1;
        params.active_physical_tool = PhysicalToolIndex::from_raw(0);
        bool changed = false;
        const string chunked = render_chunked(printer, action, chunk_size, [&] {
            changed = !changed;
            params.physical_tool_mask = changed ? 0 : 1;
            params.active_physical_tool = changed ? decltype(params.active_physical_tool)(NoTool {}) : PhysicalToolIndex::from_raw(0);
        });
        REQUIRE(chunked == in_one_go);
    }
}

TEST_CASE("connect::GcodeMetaRenderer retries final continuation chunks", "[connect]") {
    const auto repeated = [](string_view part, size_t count) {
        string value;
        for (size_t i = 0; i < count; i++) {
            value += part;
        }
        return value;
    };

    const string extruder_type = "Direct Drive," + repeated("DirectDrive,", 19);
    const string extruder_variant_list = "Direct Drive Variant," + repeated("DirectDriveVariant,", 11);
    const string inherits_group = "Prusa COR group;" + repeated("PrusaCORgroup;", 15);
    const string initial_layer_acceleration = repeated("500,", 30);

    string metadata;
    metadata += "; extruder_type = " + extruder_type + "\n";
    metadata += "; extruder_variant_list = " + extruder_variant_list + "\n";
    metadata += "; inherits_group = " + inherits_group + "\n";
    metadata += "; initial_layer_acceleration = " + initial_layer_acceleration + "\n";

    string expected;
    expected += "\"extruder_type\":\"" + extruder_type + "\",";
    expected += "\"extruder_variant_list\":\"" + extruder_variant_list + "\",";
    expected += "\"inherits_group\":\"" + inherits_group + "\",";
    expected += "\"initial_layer_acceleration\":\"" + initial_layer_acceleration + "\",";

    for (size_t chunk_size = 480; chunk_size <= 530; chunk_size++) {
        CAPTURE(chunk_size);
        const string rendered = render_metadata(metadata, chunk_size);
        REQUIRE(rendered == expected);
        REQUIRE(is_json_object_with_fields("{" + rendered + "\"sentinel\":true}", 5));
    }
}

TEST_CASE("connect::GcodeMetaRenderer handles exact-length final lines", "[connect]") {
    const string value(72, 'x');
    const string line = "; long = " + value;
    REQUIRE(line.size() == 81);

    for (const string_view suffix : { string_view { "\n" }, string_view {} }) {
        CAPTURE(suffix);
        const string rendered = render_metadata(line + string(suffix), 512);
        REQUIRE(rendered == "\"long\":\"" + value + "\",");
        REQUIRE(is_json_object_with_fields("{" + rendered + "\"sentinel\":true}", 2));
    }
}

TEST_CASE("connect::GcodeMetaRenderer preserves empty final continuation chunks", "[connect]") {
    const string filler(419, 'f');
    const string long_value(72, 'x');

    const auto make_chunks = [&](bool with_following_field) {
        std::vector<std::pair<string, bool>> chunks;
        const auto append_line = [&](string line) {
            while (line.size() >= 81) {
                chunks.emplace_back(line.substr(0, 81), false);
                line.erase(0, 81);
            }
            chunks.emplace_back(std::move(line), true);
        };

        append_line("; filler = " + filler);
        append_line("; long = " + long_value);
        if (with_following_field) {
            append_line("; after = after-value");
        }
        return chunks;
    };

    for (const bool with_following_field : { false, true }) {
        CAPTURE(with_following_field);
        ChunkedMetadataReader reader(make_chunks(with_following_field));
        const string rendered = render_metadata(reader, 512);
        string expected = "\"filler\":\"" + filler + "\",\"long\":\"" + long_value + "\",";
        if (with_following_field) {
            expected += "\"after\":\"after-value\",";
        }
        REQUIRE(rendered == expected);
        REQUIRE(is_json_object_with_fields("{" + rendered + "\"sentinel\":true}", with_following_field ? 4 : 3));
    }
}

TEST_CASE("connect::GcodeMetaRenderer retries escaped final continuation chunks", "[connect]") {
    const string filler(416, 'f');
    const string value(72, 'x');
    std::vector<std::pair<string, bool>> chunks;
    string filler_line = "; filler = " + filler;
    while (filler_line.size() >= 81) {
        chunks.emplace_back(filler_line.substr(0, 81), false);
        filler_line.erase(0, 81);
    }
    chunks.emplace_back(std::move(filler_line), true);
    chunks.emplace_back("; long = " + value, false);
    chunks.emplace_back("\"", true);

    ChunkedMetadataReader reader(std::move(chunks));
    GcodeMetaRenderer renderer(&reader);
    string rendered;
    uint8_t buffer[1024];
    auto [result, amount] = renderer.render(buffer, 512);
    REQUIRE(result == JsonResult::Incomplete);
    REQUIRE(amount == 508);
    rendered.append(reinterpret_cast<const char *>(buffer), amount);

    std::tie(result, amount) = renderer.render(buffer, 512);
    REQUIRE(result == JsonResult::Complete);
    rendered.append(reinterpret_cast<const char *>(buffer), amount);

    const string expected = "\"filler\":\"" + filler + "\",\"long\":\"" + value + "\\\"\",";
    REQUIRE(rendered == expected);
    REQUIRE(is_json_object_with_fields("{" + rendered + "\"sentinel\":true}", 3));
}

TEST_CASE("connect::GcodeMetaRenderer does not detect thumbnail headers in string continuations", "[connect]") {
    ChunkedMetadataReader reader({
        { "; long = value", false },
        { "; thumbnail begin 32x32 24", true },
    });

    const string rendered = render_metadata(reader, 256);
    const string expected = "\"long\":\"value; thumbnail begin 32x32 24\",";
    REQUIRE(rendered == expected);
    REQUIRE(is_json_object_with_fields("{" + rendered + "\"sentinel\":true}", 2));
}

TEST_CASE("connect::GcodeMetaRenderer skips thumbnail payloads", "[connect]") {
    const string metadata = "; before = before-value\n"
                            "; thumbnail begin 32x32 24\n"
                            "; AAAAAAAAAAAAAAAAAAAAAAAA=\n"
                            "; BBBBBBBBBBBBBBBBBBBBBBBB=\n"
                            "; thumbnail end\n"
                            "; thumbnail_QOI begin 32x32 24\n"
                            "; CCCCCCCCCCCCCCCCCCCCCCCC=\n"
                            "; DDDDDDDDDDDDDDDDDDDDDDDD=\n"
                            "; thumbnail_QOI end\n"
                            "; after = after-value\n";
    const string expected = "\"before\":\"before-value\",\"after\":\"after-value\",";

    for (size_t chunk_size = 64; chunk_size <= 128; chunk_size++) {
        CAPTURE(chunk_size);
        const string rendered = render_metadata(metadata, chunk_size);
        REQUIRE(rendered == expected);
        REQUIRE(is_json_object_with_fields("{" + rendered + "\"sentinel\":true}", 3));
    }
}

TEST_CASE("connect::GcodeMetaRenderer recognizes only matching standalone thumbnail markers", "[connect]") {
    const string metadata = "; before = before-value\n"
                            "; thumbnail begin 32x32 24\n"
                            "; AAAAAAAAAAAAAAAAAAAAAAAA=\n"
                            "; thumbnail_QOI end\n"
                            "; leaked = bad\n"
                            "; thumbnail end\t\n"
                            "; after = after-value\n";
    const string expected = "\"before\":\"before-value\",\"after\":\"after-value\",";
    const string rendered = render_metadata(metadata, 128);
    REQUIRE(rendered == expected);
    REQUIRE(is_json_object_with_fields("{" + rendered + "\"sentinel\":true}", 3));
}

TEST_CASE("connect::GcodeMetaRenderer ignores thumbnail markers from non-plaintext readers", "[connect]") {
    MetadataReader reader("; thumbnail begin 32x32 24\n"
                          "; layer_height = 0.2\n",
        false);
    REQUIRE(render_metadata(reader, 128) == "\"layer_height\":0.20,");
}

TEST_CASE("connect::GcodeMetaRenderer rejects malformed thumbnail openers", "[connect]") {
    const string metadata = "; before = before-value\n"
                            "; thumbnail begin 32x32 24 = note\n"
                            "; leaked = visible\n"
                            "; after = after-value\n";
    const string expected = "\"before\":\"before-value\",\"thumbnail begin 32x32 24\":\"note\",\"leaked\":\"visible\",\"after\":\"after-value\",";
    REQUIRE(render_metadata(metadata, 128) == expected);

    const string malformed_numeric = "; thumbnail begin 32x32-1\n"
                                     "; after = after-value\n";
    REQUIRE(render_metadata(malformed_numeric, 128) == "\"after\":\"after-value\",");

    const string wide_separator = "; thumbnail begin 32x32"
        + string(70, '\t')
        + "24\n"
        + "; leaked = ignored\n"
        + "; thumbnail end\n"
        + "; after = after-value\n";
    REQUIRE(render_metadata(wide_separator, 128) == "\"after\":\"after-value\",");

    const string oversized = "; thumbnail begin 32x32 4294967296\n"
                             "; after = after-value\n";
    REQUIRE(render_metadata(oversized, 128) == "\"after\":\"after-value\",");
}

TEST_CASE("connect::GcodeMetaRenderer ignores thumbnail markers in split-line tails", "[connect]") {
    ChunkedMetadataReader header_tail_reader({
        { "; comment " + string(71, 'c'), false },
        { "; thumbnail begin 32x32 24", true },
        { "; after = after-value", true },
    });
    REQUIRE(render_metadata(header_tail_reader, 128) == "\"after\":\"after-value\",");

    ChunkedMetadataReader end_tail_reader({
        { "; thumbnail begin 32x32 24", true },
        { "; payload " + string(71, 'p'), false },
        { "; thumbnail end", true },
        { "; leaked = bad", true },
        { "; thumbnail end\t", true },
        { "; after = after-value", true },
    });
    REQUIRE(render_metadata(end_tail_reader, 128) == "\"after\":\"after-value\",");

    ChunkedMetadataReader payload_length_reader({
        { "; thumbnail begin 17x17 4", true },
        { "; QU", false },
        { "JD", true },
        { "; layer_height = 0.2", true },
    });
    REQUIRE(render_metadata(payload_length_reader, 128) == "\"layer_height\":0.20,");

    ChunkedMetadataReader wrapped_padding_reader({
        { "; thumbnail begin 17x17 4", true },
        { "; Q", true },
        { "; Q==", true },
        { "; layer_height = 0.2", true },
    });
    REQUIRE(render_metadata(wrapped_padding_reader, 128) == "\"layer_height\":0.20,");

    ChunkedMetadataReader overlong_payload_reader({
        { "; thumbnail begin 17x17 80", true },
        { string(";") + string(80, 'A'), false },
        { string(4, 'A'), true },
        { "; layer_height = 0.2", true },
        { "; thumbnail end", true },
        { "; after = after-value", true },
    });
    REQUIRE(render_metadata(overlong_payload_reader, 128) == "\"after\":\"after-value\",");

    ChunkedMetadataReader split_padding_reader({
        { "; thumbnail begin 17x17 84", true },
        { string(";") + string(79, 'A') + "=", false },
        { "AAAA", true },
        { "; leaked = bad", true },
        { "; thumbnail end", true },
        { "; after = after-value", true },
    });
    REQUIRE(render_metadata(split_padding_reader, 128) == "\"after\":\"after-value\",");
}

TEST_CASE("connect::GcodeMetaRenderer respects plaintext reader physical line starts", "[connect]") {
    constexpr size_t seek_position = 5000;
    constexpr size_t file_size = 80000;
    const string gcode_line = string(81, 'G') + "; thumbnail begin 32x32 24\n";
    const string first_gcode_line = gcode_line;

    const auto make_source = [&](size_t second_line_start) {
        string source = first_gcode_line;
        REQUIRE(second_line_start >= source.size());
        source += string(second_line_start - source.size(), 'G');
        source.back() = '\n';
        source += gcode_line;
        source += "; after = after-value\n";
        REQUIRE(source.size() < file_size);
        source += string(file_size - source.size(), 'G');
        REQUIRE(source.size() == file_size);
        return source;
    };

    const auto render_plaintext = [](const string &source) {
        auto file = unique_file_ptr(tmpfile());
        REQUIRE(file != nullptr);
        REQUIRE(fwrite(source.data(), 1, source.size(), file.get()) == source.size());
        REQUIRE(fflush(file.get()) == 0);
        REQUIRE(fseek(file.get(), 0, SEEK_SET) == 0);

        struct stat stat_info = {};
        stat_info.st_size = source.size();
        PlainGcodeReader reader(std::move(file), stat_info);
        return render_metadata(reader, 128);
    };

    // The seek lands on the start of a split G-code line. Its comment tail is
    // still a continuation, not a standalone thumbnail marker.
    REQUIRE(render_plaintext(make_source(seek_position)) == "\"after\":\"after-value\",");
    // The seek lands exactly on an inline comment inside a G-code line. The
    // reader must discard the tail and resume at the next physical line.
    REQUIRE(render_plaintext(make_source(seek_position - 81)) == "\"after\":\"after-value\",");

    const string padded_end = "; thumbnail begin 32x32 24\n"
        + string(81, ' ')
        + "; thumbnail end\n"
        + "; after = after-value\n";
    REQUIRE(render_plaintext(padded_end) == "\"after\":\"after-value\",");

    const string crlf_end = "; thumbnail end" + string(81 - strlen("; thumbnail end"), '\t');
    const string crlf = "; thumbnail begin 32x32 24\r\n"
        + crlf_end + "\r\n"
        + "; after = after-value\r\n";
    REQUIRE(render_plaintext(crlf) == "\"after\":\"after-value\",");

    const string vertical_prefix = "; thumbnail begin 32x32 24\n"
        + string(81, '\v')
        + "; thumbnail end\n"
        + "; leaked = bad\n"
        + "; thumbnail end\n"
        + "; after = after-value\n";
    REQUIRE(render_plaintext(vertical_prefix) == "\"after\":\"after-value\",");

    const string vertical_opener = string("\v; thumbnail begin 32x32 24\n")
        + "; leaked = visible\n"
        + "; thumbnail end\n"
        + "; after = after-value\n";
    REQUIRE(render_plaintext(vertical_opener) == "\"leaked\":\"visible\",\"after\":\"after-value\",");

    const string vertical_closer = string("; thumbnail begin 32x32 24\n")
        + "\v; thumbnail end\n"
        + "; leaked = bad\n"
        + "; thumbnail end\n"
        + "; after = after-value\n";
    REQUIRE(render_plaintext(vertical_closer) == "\"after\":\"after-value\",");

    const string missing_closer = string("; thumbnail begin 32x32 24\n")
        + "; payload = ignored\n"
        + "G28\n"
        + "; layer_height = 0.2\n";
    REQUIRE(render_plaintext(missing_closer) == "\"layer_height\":0.20,");

    const string metadata_before_gcode = string("; thumbnail begin 17x17 4\n")
        + "; QUJD\n"
        + "; layer_height = 0.2\n"
        + "G28\n";
    REQUIRE(render_plaintext(metadata_before_gcode) == "\"layer_height\":0.20,");

    const string split_padding = string("; thumbnail begin 17x17 84\n")
        + string(";") + string(79, 'A') + "=AAAA\n"
        + "; leaked = bad\n"
        + "; thumbnail end\n"
        + "; after = after-value\n";
    REQUIRE(render_plaintext(split_padding) == "\"after\":\"after-value\",");

    const string invalid_padding = "; thumbnail begin 17x17 4\n"
                                   "; A===\n"
                                   "; QUJDRA==\n"
                                   "; thumbnail end\n"
                                   "; after = after-value\n";
    REQUIRE(render_plaintext(invalid_padding) == "\"after\":\"after-value\",");

    const string padding_before_more_payload = "; thumbnail begin 17x17 8\n"
                                               "; AA==\n"
                                               "; AAAA\n"
                                               "; leaked = bad\n"
                                               "; thumbnail end\n"
                                               "; after = after-value\n";
    REQUIRE(render_plaintext(padding_before_more_payload) == "\"after\":\"after-value\",");
}

TEST_CASE("connect::PreviewRenderer and metadata share plaintext thumbnail grammar", "[connect]") {
    const auto render_plain_preview = [](const string &source, std::optional<transfers::PartialFile::State> validity = std::nullopt) {
        auto file = unique_file_ptr(tmpfile());
        REQUIRE(file != nullptr);
        REQUIRE(fwrite(source.data(), 1, source.size(), file.get()) == source.size());
        REQUIRE(fflush(file.get()) == 0);
        REQUIRE(fseek(file.get(), 0, SEEK_SET) == 0);

        struct stat stat_info = {};
        stat_info.st_size = source.size();
        PlainGcodeReader reader(std::move(file), stat_info);
        reader.set_validity(validity);
        return render_preview(reader, 64);
    };

    const string preview = "; thumbnail begin  17x17 8\n; QUJDRA==\n";
    REQUIRE(render_plain_preview(preview) == "\"preview\":\"QUJDRA==\",");

    const string wide_separator = "; thumbnail begin 17x17"
        + string(70, '\t')
        + "8\n; QUJDRA==\n";
    REQUIRE(render_plain_preview(wide_separator) == "\"preview\":\"QUJDRA==\",");

    const string trailing_junk = "; thumbnail begin 17x17 8"
        + string(60, ' ')
        + "junk\n; QUJDRA==\n";
    REQUIRE(render_plain_preview(trailing_junk).empty());

    const string failed_skip = string("; thumbnail begin 16x16 100000\n")
        + "; thumbnail begin 17x17 8\n; QUJDRA==\n";
    REQUIRE(render_plain_preview(failed_skip) == "\"preview\":\"QUJDRA==\",");

    const string unavailable_destination = string("; thumbnail begin 16x16 1000\n")
        + "; thumbnail begin 17x17 4\n; QUJD\n"
        + string(1200, 'X');
    REQUIRE(render_plain_preview(
                unavailable_destination,
                transfers::PartialFile::State { transfers::PartialFile::ValidPart { 0, 200 }, std::nullopt, unavailable_destination.size() })
        == "\"preview\":\"QUJD\",");

    const string unavailable_predecessor_opener = "; thumbnail begin 16x16 100\n";
    const string unavailable_predecessor_prefix = unavailable_predecessor_opener
        + "; thumbnail begin 17x17 4\n; QUJD\n";
    const size_t unavailable_predecessor_target = unavailable_predecessor_opener.size() + 100;
    REQUIRE(unavailable_predecessor_prefix.size() < unavailable_predecessor_target);
    const string unavailable_predecessor = unavailable_predecessor_prefix
        + string(unavailable_predecessor_target - unavailable_predecessor_prefix.size(), 'X')
        + string(10, 'X');
    REQUIRE(render_plain_preview(
                unavailable_predecessor,
                transfers::PartialFile::State {
                    transfers::PartialFile::ValidPart { 0, unavailable_predecessor_target - 1 },
                    transfers::PartialFile::ValidPart { unavailable_predecessor_target, unavailable_predecessor.size() },
                    unavailable_predecessor.size(),
                })
        == "\"preview\":\"QUJD\",");

    const size_t unavailable_range_target = unavailable_predecessor_target;
    const string unavailable_range = unavailable_predecessor;
    REQUIRE(render_plain_preview(
                unavailable_range,
                transfers::PartialFile::State {
                    transfers::PartialFile::ValidPart { 0, unavailable_range_target - 2 },
                    transfers::PartialFile::ValidPart { unavailable_range_target - 1, unavailable_range.size() },
                    unavailable_range.size(),
                })
        == "\"preview\":\"QUJD\",");

    const string inline_after_skip = string("; thumbnail begin 16x16 11\n")
        + "; AAAA\n"
        + "G28 ; thumbnail begin 17x17 4\n"
        + "; QUJD\n"
        + "; thumbnail begin 17x17 4\n"
        + "; REVG\n";
    REQUIRE(render_plain_preview(inline_after_skip) == "\"preview\":\"REVG\",");
}

TEST_CASE("connect::GcodeMetaRenderer does not rewind short plaintext files", "[connect]") {
    const string source = "; before = before-value\nG28\n; after = after-value\n";
    auto file = unique_file_ptr(tmpfile());
    REQUIRE(file != nullptr);
    REQUIRE(fwrite(source.data(), 1, source.size(), file.get()) == source.size());
    REQUIRE(fflush(file.get()) == 0);
    REQUIRE(fseek(file.get(), 0, SEEK_SET) == 0);

    struct stat stat_info = {};
    stat_info.st_size = source.size();
    PlainGcodeReader reader(std::move(file), stat_info);
    REQUIRE(render_metadata(reader, 128) == "\"before\":\"before-value\",\"after\":\"after-value\",");
}

TEST_CASE("connect::GcodeMetaRenderer recognizes padded markers split at the buffer boundary", "[connect]") {
    const string padded_begin = "; thumbnail begin 32x32 24" + string(81 - strlen("; thumbnail begin 32x32 24"), '\t');
    const string padded_end = "; thumbnail end" + string(81 - strlen("; thumbnail end"), '\t');
    const string padded_end_overflow = "; thumbnail end" + string(82 - strlen("; thumbnail end"), '\t');
    REQUIRE(padded_begin.size() == 81);
    REQUIRE(padded_end.size() == 81);
    REQUIRE(padded_end_overflow.size() == 82);

    ChunkedMetadataReader opener_reader({
        { "; before = before-value", true },
        { padded_begin, false },
        { "", true },
        { "; leaked = bad", true },
        { "; thumbnail end", true },
        { "; after = after-value", true },
    });
    REQUIRE(render_metadata(opener_reader, 128) == "\"before\":\"before-value\",\"after\":\"after-value\",");

    ChunkedMetadataReader closer_reader({
        { "; before = before-value", true },
        { "; thumbnail begin 32x32 24", true },
        { "; payload = ignored", true },
        { padded_end, false },
        { "", true },
        { "; after = after-value", true },
    });
    REQUIRE(render_metadata(closer_reader, 128) == "\"before\":\"before-value\",\"after\":\"after-value\",");

    ChunkedMetadataReader overflow_closer_reader({
        { "; before = before-value", true },
        { "; thumbnail begin 32x32 24", true },
        { "; payload = ignored", true },
        { padded_end_overflow.substr(0, 81), false },
        { padded_end_overflow.substr(81), true },
        { "; after = after-value", true },
    });
    REQUIRE(render_metadata(overflow_closer_reader, 128) == "\"before\":\"before-value\",\"after\":\"after-value\",");
}

TEST_CASE("connect::PreviewRenderer preserves partial final base64 groups", "[connect]") {
    const std::pair<string_view, string_view> cases[] = {
        { "A", "\"preview\":\"QQ==\"," },
        { "AB", "\"preview\":\"QUI=\"," },
        { "ABC", "\"preview\":\"QUJD\"," },
    };

    for (const auto &[decoded, expected] : cases) {
        for (size_t chunk_size = 17; chunk_size <= 32; chunk_size++) {
            CAPTURE(decoded, chunk_size);
            REQUIRE(render_preview(decoded, chunk_size) == expected);
        }
    }
}

TEST_CASE("connect::PreviewRenderer does not reread after a terminal partial group", "[connect]") {
    ScriptedThumbnailReader thumbnail({ "ABC", "D" });
    PreviewReader reader(thumbnail);
    PreviewRenderer renderer(&reader);
    string output;

    for (;;) {
        uint8_t buffer[64];
        const auto [result, amount] = renderer.render(buffer, 20);
        REQUIRE(amount <= 20);
        REQUIRE((result == JsonResult::Complete || result == JsonResult::Incomplete));
        output.append(reinterpret_cast<const char *>(buffer), amount);
        if (result == JsonResult::Complete) {
            break;
        }
        REQUIRE(amount > 0);
    }

    REQUIRE(output == "\"preview\":\"QUJDRA==\",");
    REQUIRE_FALSE(thumbnail.tried_read_after_terminal());
}

TEST_CASE("connect::PreviewRenderer handles a zero-byte terminal read once", "[connect]") {
    ScriptedThumbnailReader thumbnail({ "ABC" });
    PreviewReader reader(thumbnail);
    PreviewRenderer renderer(&reader);
    uint8_t buffer[64];
    const auto [result, amount] = renderer.render(buffer, 20);

    REQUIRE(result == JsonResult::Complete);
    REQUIRE(string(reinterpret_cast<const char *>(buffer), amount) == "\"preview\":\"QUJD\",");
    REQUIRE_FALSE(thumbnail.tried_read_after_terminal());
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

    // The test printer has a single tool. Swapping its material after every chunk, at every possible place in the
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
