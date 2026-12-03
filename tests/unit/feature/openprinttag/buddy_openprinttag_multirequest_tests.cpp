#include <vector>

#include <catch2/catch_test_macros.hpp>

#include <feature/openprinttag/requests_read_multi.hpp>
#include <utils/byte_utils.hpp>

using namespace buddy::openprinttag;

thread_local std::vector<const Request *> request_log;

const ToolTag tool_tag { VirtualToolIndex::from_raw(0), 10 };

void Request::issue() {
    request_log.push_back(this);
}

std::optional<ToolTag> ToolTag::for_tool_ephemeral(VirtualToolIndex tool) {
    return std::nullopt;
}

std::optional<ToolTag> ToolTag::for_tool_assigned(VirtualToolIndex tool) {
    return std::nullopt;
}

TEST_CASE("buddy::openprinttag::MultiRequest") {
    using Request = MultiReadFieldRequest<
        MainField::material_name,
        MainField::nominal_netto_full_weight,
        MainField::nominal_netto_full_weight,
        ValuePack<
            AuxField::consumed_weight,
            MainField::nominal_netto_full_weight> {}>;

    request_log.clear();
    Request r { tool_tag };

    // Requests should be issued only once issue() is called
    CHECK(request_log.empty());

    const auto test_issue = [&] {
        r.issue();

        // MultiReadRequest is supposed to deduplicate fields and issue them all in order
        REQUIRE(request_log.size() == 3);
        CHECK(request_log[0] == &r.request<MainField::material_name>());
        CHECK(request_log[1] == &r.request<MainField::nominal_netto_full_weight>());
        CHECK(request_log[2] == &r.request<AuxField::consumed_weight>());
    };

    {
        INFO("First issue");
        test_issue();
    }

    {
        // Test that repeating the issue() command does everything the same
        INFO("Second issue");
        request_log.clear();
        test_issue();
    }
}

TEST_CASE("buddy::openprinttag::MultiRequest grouping") {
    using Request = MultiReadFieldRequest<
        MainField::material_name,
        AuxField::consumed_weight,
        MainField::nominal_netto_full_weight>;

    request_log.clear();
    Request r { tool_tag };

    r.issue();

    // Multirequest should group main field requests together to reduce read cache misses
    REQUIRE(request_log.size() == 3);
    CHECK(request_log[0] == &r.request<MainField::material_name>());
    CHECK(request_log[1] == &r.request<MainField::nominal_netto_full_weight>());
    CHECK(request_log[2] == &r.request<AuxField::consumed_weight>());
}

TEST_CASE("buddy::openprinttag::MultiRequestRef") {
    using Request = MultiReadFieldRequest<
        MainField::material_name,
        MainField::nominal_netto_full_weight,
        MainField::nominal_netto_full_weight,
        AuxField::consumed_weight>;

    request_log.clear();
    Request r { tool_tag };

    using Ref = buddy::openprinttag::MultiReadFieldRequestRef<MainField::nominal_netto_full_weight, AuxField::consumed_weight>;
    Ref ref { r };
    CHECK(sizeof(ref) == sizeof(void *) * 2);
    CHECK(&ref.request<MainField::nominal_netto_full_weight>() == &r.request<MainField::nominal_netto_full_weight>());
    CHECK(&ref.request<AuxField::consumed_weight>() == &r.request<AuxField::consumed_weight>());
}

namespace {

/// Finishes any request, which only the request manager can do otherwise
struct RequestFinisher : Request {
    static void finish(Request &request, std::expected<std::monostate, Error> result) {
        (request.*(&RequestFinisher::set_finished))(result);
    }
};

/// The report of a multirequest whose second request failed with @p error
MultiRequestBase::Report report_with_error(Request::Error error) {
    MultiReadFieldRequest<MainField::material_name, MainField::nominal_netto_full_weight> r { tool_tag };
    r.issue();
    RequestFinisher::finish(r.request<MainField::material_name>(), std::monostate {});
    RequestFinisher::finish(r.request<MainField::nominal_netto_full_weight>(), std::unexpected(error));
    REQUIRE(r.finished());
    return r.report();
}

} // namespace

TEST_CASE("buddy::openprinttag::MultiRequest report of an unimplemented request") {
    // Not expected from the reader, but the code comes from it - must degrade, not crash
    const auto report = report_with_error(Request::Error::not_implemented);
    CHECK(report.any_unrecoverable_error);
    CHECK(report.any_significant_error);
    CHECK_FALSE(report.any_recoverable_error);
}

TEST_CASE("buddy::openprinttag::MultiRequest report of a disabled radio") {
    const auto report = report_with_error(Request::Error::radio_disabled);
    CHECK(report.any_recoverable_error);
    CHECK(report.any_significant_error);
    CHECK_FALSE(report.any_unrecoverable_error);
}

TEST_CASE("buddy::openprinttag::MultiRequest is finished only when all its requests are") {
    MultiReadFieldRequest<MainField::material_name, MainField::nominal_netto_full_weight> r { tool_tag };
    r.issue();
    RequestFinisher::finish(r.request<MainField::nominal_netto_full_weight>(), std::unexpected(Request::Error::other));
    CHECK_FALSE(r.finished());

    RequestFinisher::finish(r.request<MainField::material_name>(), std::monostate {});
    CHECK(r.finished());
}
