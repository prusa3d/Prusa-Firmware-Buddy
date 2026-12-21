/// @file
#include <catch2/catch_test_macros.hpp>

#include <feature/openprinttag/request_manager.hpp>
#include <feature/openprinttag/requests_write.hpp>
#include <feature/openprinttag/tool_tag.hpp>
#include <prusa3d/nfc/command/AcceptEvent_1_0.h>
#include <prusa3d/nfc/command/Request_1_0.h>
#include <prusa3d/nfc/event/Event_1_0.h>
#include <timing.h>

#include <cstring>
#include <deque>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

using namespace buddy::openprinttag;

// VirtualToolIndex::all() does not skip disabled tools, so the tests never call is_enabled(). GCC removes the
// call, but clang keeps a reference to it, and the link fails without a definition.
template <>
bool VirtualToolIndex::is_enabled() const {
    return true;
}
using Error = Request::Error;

namespace {

uint32_t now_ms = 0;
bool openprinttag_enabled = true;

constexpr auto tool0 = VirtualToolIndex::from_raw(0);
constexpr int32_t request_timeout_ms = Manager::request_timeout_ms;

/// A request as the ANFC got it
struct ReceivedRequest {
    uint16_t request_id;
    prusa3d_nfc_request_RequestData_1_0 data;

    bool is_enable_radio() const { return prusa3d_nfc_request_RequestData_1_0_is_enable_radio_(&data); }
    bool is_disable_radio() const { return prusa3d_nfc_request_RequestData_1_0_is_disable_radio_(&data); }
    bool is_forget_tag() const { return prusa3d_nfc_request_RequestData_1_0_is_forget_tag_(&data); }
    bool is_write_field() const { return prusa3d_nfc_request_RequestData_1_0_is_write_field_(&data); }
};

/// The ANFC side of the modbus: holds the events for the host and records its requests
class FakeANFC final : public anfc::modbus::Client {
public:
    std::vector<ReceivedRequest> requests;

    bool read(anfc::Device, anfc::modbus::Event &event) final {
        if (events_.empty()) {
            event.size = 0;
        } else {
            event = events_.front();
        }
        return true;
    }

    bool write(anfc::Device, const anfc::modbus::Request &request) final {
        prusa3d_nfc_command_Request_Request_1_0 object;
        size_t size = request.size;
        REQUIRE(prusa3d_nfc_command_Request_Request_1_0_deserialize_(&object, reinterpret_cast<const uint8_t *>(request.data.data()), &size) == 0);
        requests.push_back({ .request_id = object.request_id.value, .data = object.request });
        return true;
    }

    bool write(anfc::Device, const anfc::modbus::AcceptEvent &accept_event) final {
        prusa3d_nfc_command_AcceptEvent_Request_1_0 object;
        size_t size = accept_event.size;
        REQUIRE(prusa3d_nfc_command_AcceptEvent_Request_1_0_deserialize_(&object, reinterpret_cast<const uint8_t *>(accept_event.data.data()), &size) == 0);
        REQUIRE_FALSE(events_.empty());
        REQUIRE(object.event_id.value == event_ids_.front());
        events_.pop_front();
        event_ids_.pop_front();
        return true;
    }

    void tag_detected(TagID tag, uint8_t uid_byte) {
        prusa3d_nfc_event_EventData_1_0 data;
        prusa3d_nfc_event_EventData_1_0_select_tag_detected_(&data);
        data.tag_detected.tag.value = tag;
        std::memset(data.tag_detected.uid, uid_byte, sizeof(data.tag_detected.uid));
        enqueue(data);
    }

    void tag_lost(TagID tag) {
        prusa3d_nfc_event_EventData_1_0 data;
        prusa3d_nfc_event_EventData_1_0_select_tag_lost_(&data);
        data.tag_lost.tag.value = tag;
        enqueue(data);
    }

    void request_done_empty(uint16_t request_id) {
        prusa3d_nfc_event_EventData_1_0 data;
        prusa3d_nfc_event_EventData_1_0_select_request_done_(&data);
        data.request_done.request_id.value = request_id;
        prusa3d_nfc_request_RequestResult_1_0_select_empty_(&data.request_done.result);
        enqueue(data);
    }

    void request_done_write_field(uint16_t request_id, std::optional<Error> error) {
        prusa3d_nfc_event_EventData_1_0 data;
        prusa3d_nfc_event_EventData_1_0_select_request_done_(&data);
        data.request_done.request_id.value = request_id;
        prusa3d_nfc_request_RequestResult_1_0_select_write_field_(&data.request_done.result);
        data.request_done.result.write_field._error = error.has_value() ? std::to_underlying(*error) : prusa3d_nfc_util_ReaderError_1_0_NO_ERROR;
        enqueue(data);
    }

    bool has_pending_events() const {
        return !events_.empty();
    }

private:
    void enqueue(const prusa3d_nfc_event_EventData_1_0 &data) {
        prusa3d_nfc_event_Event_1_0 event;
        event.event_id.value = ++last_event_id_;
        event.data = data;

        anfc::modbus::Event modbus_event {};
        size_t size = sizeof(modbus_event.data);
        REQUIRE(prusa3d_nfc_event_Event_1_0_serialize_(&event, reinterpret_cast<uint8_t *>(modbus_event.data.data()), &size) == 0);
        modbus_event.size = static_cast<uint16_t>(size);

        events_.push_back(modbus_event);
        event_ids_.push_back(event.event_id.value);
    }

    std::deque<anfc::modbus::Event> events_;
    std::deque<uint16_t> event_ids_;
    uint16_t last_event_id_ = 0;
};

/// A fresh manager for every test, because the requests find it through the global accessor
void reset_manager() {
    std::destroy_at(&manager());
    std::construct_at(&manager());
    openprinttag_enabled = true;
}

/// One manager step, with time moving on far enough for the event poll
void step(FakeANFC &anfc) {
    now_ms += Manager::event_poll_interval_ms;
    std::ignore = manager().step(anfc);
}

/// Steps until the ANFC has no events for the host
void deliver_events(FakeANFC &anfc) {
    for (int i = 0; i < 16 && anfc.has_pending_events(); i++) {
        step(anfc);
    }
    REQUIRE_FALSE(anfc.has_pending_events());
}

/// Enables the radio, as the manager does first
void start(FakeANFC &anfc) {
    reset_manager();
    step(anfc);
    REQUIRE(anfc.requests.size() == 1);
    REQUIRE(anfc.requests.back().is_enable_radio());
    anfc.request_done_empty(anfc.requests.back().request_id);
    deliver_events(anfc);
}

constexpr uint8_t uid_byte = 0x42;

ToolTag tool_tag() {
    TagUID uid;
    uid.data.fill(uid_byte);
    return ToolTag { tool0, uid.hash() };
}

using WriteRequest = WriteFieldRequest<AuxField::consumed_weight>;

} // namespace

uint32_t ticks_ms() {
    return now_ms;
}

namespace buddy::openprinttag {

bool is_openprinttag_reader_ready() {
    return true;
}

bool is_openprinttag_enabled(VirtualToolIndex) {
    return openprinttag_enabled;
}

} // namespace buddy::openprinttag

TEST_CASE("openprinttag::Manager radio") {
    FakeANFC anfc;
    start(anfc);

    INFO("Nothing more is sent once the radio is on");
    step(anfc);
    CHECK(anfc.requests.size() == 1);

    openprinttag_enabled = false;
    step(anfc);
    REQUIRE(anfc.requests.size() == 2);
    CHECK(anfc.requests.back().is_disable_radio());
}

TEST_CASE("openprinttag::Manager tag lifecycle") {
    FakeANFC anfc;
    start(anfc);

    anfc.tag_detected(3, uid_byte);
    deliver_events(anfc);
    CHECK(manager().get_tag_uid(tool_tag()).has_value());

    INFO("A second tag is ignored while one is detected");
    anfc.tag_detected(4, uid_byte + 1);
    deliver_events(anfc);
    CHECK(manager().get_tag_uid(tool_tag()).has_value());

    anfc.tag_lost(3);
    deliver_events(anfc);
    CHECK_FALSE(manager().get_tag_uid(tool_tag()).has_value());

    INFO("The lost tag is forgotten on the next step");
    step(anfc);
    REQUIRE(anfc.requests.back().is_forget_tag());
    CHECK(anfc.requests.back().data.forget_tag.tag.value == 3);

    INFO("A tag detected before the forget is answered is ignored");
    anfc.tag_detected(4, uid_byte);
    deliver_events(anfc);
    CHECK_FALSE(manager().get_tag_uid(tool_tag()).has_value());

    anfc.request_done_empty(anfc.requests.back().request_id);
    anfc.tag_detected(3, uid_byte);
    deliver_events(anfc);
    CHECK(manager().get_tag_uid(tool_tag()).has_value());
}

TEST_CASE("openprinttag::Manager tag requests") {
    FakeANFC anfc;
    start(anfc);

    SECTION("A request for an absent tag fails at once") {
        WriteRequest request { tool_tag(), 1.0f };
        request.issue();
        step(anfc);
        REQUIRE(request.finished());
        CHECK(request.error() == Error::other);
        CHECK(anfc.requests.size() == 1);
    }

    SECTION("A request is sent with the TagID and finished by its answer") {
        anfc.tag_detected(3, uid_byte);
        deliver_events(anfc);

        WriteRequest request { tool_tag(), 1.0f };
        request.issue();
        step(anfc);
        REQUIRE(anfc.requests.back().is_write_field());
        CHECK(anfc.requests.back().data.write_field.field.tag.value == 3);
        CHECK_FALSE(request.finished());

        anfc.request_done_write_field(anfc.requests.back().request_id, std::nullopt);
        deliver_events(anfc);
        REQUIRE(request.finished());
        CHECK_FALSE(request.has_error());
    }

    SECTION("An unanswered request times out") {
        anfc.tag_detected(3, uid_byte);
        deliver_events(anfc);

        WriteRequest request { tool_tag(), 1.0f };
        request.issue();
        step(anfc);
        REQUIRE(anfc.requests.back().is_write_field());

        now_ms += request_timeout_ms;
        step(anfc);
        REQUIRE(request.finished());
        CHECK(request.error() == Error::other);
    }
}

TEST_CASE("openprinttag::Request error_from_reader") {
    CHECK(Request::error_from_reader(std::to_underlying(Error::field_collision)) == Error::field_collision);

    INFO("A code from a newer reader is not a valid Error");
    CHECK(Request::error_from_reader(std::to_underlying(Error::_cnt)) == Error::other);
    CHECK(Request::error_from_reader(254) == Error::other);
}
