#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <unordered_map>
#include <string>
#include <vector>
#include <fstream>
#include <span>
#include <utils/byte_utils.hpp>
#include <ranges>

#include <test_utils/formatters.hpp>

#include <openprinttag/opt_reader.hpp>
#include <openprinttag/opt_backend.hpp>
#include <openprinttag/opt_fields.hpp>

using namespace openprinttag;

using ByteString = std::basic_string<std::byte>;

#include <autogen/sample_data.cpp.in>

class OPTBackend_Mock final : public OPTBackend {
public:
    struct ReadLog {
        TagID tag;
        size_t seq;
        size_t offset;
        size_t bytes;
    };
    struct WriteLog {
        TagID tag;
        size_t seq;
        size_t offset;
        size_t bytes;
    };
    struct Log {
        std::vector<ReadLog> reads;
        std::vector<WriteLog> writes;

        size_t seq_counter = 0;
    };
    Log log;

    std::unordered_map<TagID, ByteString> tag_data;
    std::vector<std::byte> tag_uid { std::byte { 0xBC }, std::byte { 0x6F }, std::byte { 0x2F }, std::byte { 0x66 }, std::byte { 0x08 }, std::byte { 0x01 }, std::byte { 0x04 }, std::byte { 0xE0 } };

    /// Makes a later read fail after it has damaged the start of its buffer, as a radio failure in the middle of a read does
    struct ReadFailure {
        /// Reads to let through before the failing one
        size_t reads_before = 0;

        size_t damaged_bytes = 0;
    };
    std::optional<ReadFailure> read_failure;

    [[nodiscard]] virtual IOResult<void> read(TagID tag, PayloadPos start, const WritableBytes &buffer) final {

        log.reads.push_back(ReadLog {
            .tag = tag,
            .seq = log.seq_counter++,
            .offset = start,
            .bytes = buffer.size(),
        });

        if (read_failure.has_value()) {
            if (read_failure->reads_before == 0) {
                std::fill_n(buffer.begin(), std::min(read_failure->damaged_bytes, buffer.size()), std::byte { 0xFF });
                read_failure.reset();
                return std::unexpected(IOError::other);
            }
            read_failure->reads_before--;
        }

        if (!tag_data.contains(tag)) {
            return std::unexpected(IOError::other);
        }

        auto &data = tag_data[tag];
        if (start + buffer.size() > data.size()) {
            return std::unexpected(IOError::outside_of_bounds);
        }

        memcpy(buffer.data(), data.data() + start, buffer.size());
        return {};
    }

    [[nodiscard]] virtual IOResult<void> write(TagID tag, PayloadPos start, const Bytes &buffer) final {
        log.writes.push_back(WriteLog {
            .tag = tag,
            .seq = log.seq_counter++,
            .offset = start,
            .bytes = buffer.size(),
        });

        if (!tag_data.contains(tag)) {
            return std::unexpected(IOError::other);
        }

        auto &data = tag_data[tag];
        if (start + buffer.size() > data.size()) {
            return std::unexpected(IOError::outside_of_bounds);
        }

        memcpy(data.data() + start, buffer.data(), buffer.size());
        return {};
    }

    [[nodiscard]] virtual bool get_event(Event &e, uint32_t current_timestamp_ms) final {
        return false;
    }

    [[nodiscard]] IOResult<size_t> get_tag_uid(TagID tag, const WritableBytes &buffer) final {
        if (tag != 0) {
            return std::unexpected(IOError::invalid_id);
        }

        if (buffer.size() < tag_uid.size()) {
            return std::unexpected(IOError::data_too_big);
        }

        memcpy(buffer.data(), tag_uid.data(), tag_uid.size());
        return tag_uid.size();
    }

    OPTBackend::IOResult<void> read_tag_info(TagID tag, TagInfo &target) final {
        if (!tag_data.contains(tag)) {
            return std::unexpected(IOError::other);
        }

        target = {
            .tlv_span = UncheckedPayloadSpan::from_offset_end(4, static_cast<PayloadPos>(tag_data[tag].size())),
        };

        return {};
    }

    virtual void
    forget_tag(TagID tag) final {
    }

    virtual void reset_state() final {
    }
};

TagField field(auto f, TagID tag = 0) {
    return { .tag = tag, .section = field_section(f), .field = std::to_underlying(f) };
};

namespace std {
std::ostream &operator<<(std::ostream &os, const OPTReader::WriteReport &report) {
    os << "{existed: " << report.field_existed << "}";
    return os;
}
} // namespace std

namespace std {
template <typename A>
bool operator==(const std::span<A> &a, const std::ranges::range auto &b) {
    return std::ranges::equal(a, b);
}
} // namespace std

void save_tag_data(const std::string_view &filename, const ByteString &data) {
    std::ofstream f;
    f.open(std::string(filename), std::ios_base::out | std::ios_base::binary);
    f.write((const char *)data.data(), data.size());
}

void test_standard_tag_main(OPTReader &reader, OPTBackend_Mock &mock) {
    mock.log = {};

    std::array<char, 128> string_buffer;
    std::array<std::byte, 128> bytes_buffer;
    std::array<uint16_t, 2> tags_buffer;
    std::array<Field, 32> fields_buffer;

    const std::array expected_fields {
        (Field)MainField::material_class,
        (Field)MainField::material_type,
        (Field)MainField::brand_name,
        (Field)MainField::material_name,
        (Field)MainField::nominal_netto_full_weight,
        (Field)MainField::transmission_distance,
        (Field)MainField::tags,
        (Field)MainField::brand_specific_instance_id,
        (Field)MainField::material_uuid,
    };
    CHECK(reader.enumerate_fields(0, Region::main, fields_buffer) == expected_fields);

    CHECK(reader.read_field_int32(field(MainField::material_type)) == std::to_underlying(MaterialType::ASA));
    CHECK(reader.read_field_int32(field(MainField::material_class)) == std::to_underlying(MaterialClass::FFF));

    CHECK(reader.read_field_int64(field(MainField::nominal_netto_full_weight)) == 0x1ffffffff);
    CHECK(reader.read_field_float(field(MainField::material_type)) == std::to_underlying(MaterialType::ASA));

    CHECK_THAT(reader.read_field_float(field(MainField::transmission_distance)).value_or(0), Catch::Matchers::WithinAbs(0.3f, 0.001f));

    CHECK(reader.read_field_string(field(MainField::brand_name), string_buffer) == std::string_view("Prusament"));
    CHECK(reader.read_field_string(field(MainField::material_name), string_buffer) == std::string_view("PLA Prusa Galaxy Black"));

    CHECK(reader.read_field_string(field(MainField::brand_specific_instance_id), string_buffer) == std::string_view { "1" });
    CHECK(reader.read_field_bytes(field(MainField::material_uuid), bytes_buffer) == tag_data::material_uuid);

    CHECK(reader.read_field_uint16_array(field(MainField::tags), tags_buffer) == std::array { (uint16_t)MaterialTag::glitter, (uint16_t)MaterialTag::abrasive });

    // Problematic reads
    std::array<char, 4> small_string_buffer;
    std::array<uint16_t, 1> small_tags_buffer;

    CHECK(reader.read_field_int32(field(MainField::nominal_netto_full_weight)) == std::unexpected(OPTReader::Error::data_too_big));

    CHECK(reader.read_field_int32(field(MainField::transmission_distance)) == std::unexpected(OPTReader::Error::wrong_field_type));

    CHECK(reader.read_field_string(field(MainField::material_name), small_string_buffer) == std::unexpected(OPTReader::Error::data_too_big));
    CHECK(reader.read_field_int32(field(MainField::secondary_color_0)) == std::unexpected(OPTReader::Error::field_not_present));

    CHECK(reader.read_field_uint16_array(field(MainField::tags), small_tags_buffer) == std::unexpected(OPTReader::Error::data_too_big));

    // Expected one read to cache in the main region
    CHECK(mock.log.reads.size() == 1);
}

TEST_CASE("OPTReader::reading_standard_sample_tag") {
    OPTBackend_Mock mock;
    OPTReader reader(mock);

    namespace td = tag_data::standard_sample_tag;
    mock.tag_data[0] = td::data;

    // Verify metadata structure
    {
        auto meta_r = reader.read_metadata(0);

        // Expecting (NOT CC - read_tag_info fakes it), TLV, NDEF header, NDEF type, metadata region
        CHECK(mock.log.reads.size() == 4);
        CHECK(mock.log.writes.size() == 0);

        REQUIRE(meta_r.has_value());
        REQUIRE(*meta_r);

        const OPTReader::TagMetadata &meta = **meta_r;
        CHECK(meta.is_valid);

        CHECK(meta.region[Region::meta].span == td::meta_span);
        CHECK(meta.region[Region::main].span == td::main_span);
        CHECK(!meta.region[Region::auxiliary].is_present());
    }

    // Read from meta region (it's actually empty)
    {
        mock.log = {};

        CHECK(reader.read_field_int32(field(MetaField::main_region_size)) == std::unexpected(OPTReader::Error::field_not_present));

        // The meta region should be in the cache from the read_metadata call, no extra reads should have happened
        CHECK(mock.log.reads.size() == 0);
    }

    test_standard_tag_main(reader, mock);

    // Read from aux region
    {
        mock.log = {};

        CHECK(reader.read_field_int32(field(AuxField::consumed_weight)) == std::unexpected(OPTReader::Error::field_not_present));

        // No extra reads - the reader should remmeber that there is no aux section
        CHECK(mock.log.reads.size() == 0);
    }
}

TEST_CASE("OPTReader::reading_standard_sample_tag_with_aux") {
    OPTBackend_Mock mock;
    OPTReader reader(mock);

    namespace td = tag_data::standard_sample_tag_with_aux;
    mock.tag_data[0] = td::data;

    std::array<Field, 32> fields_buffer;

    // Verify metadata structure
    {
        auto meta_r = reader.read_metadata(0);

        // Expecting - (NOT CC, read_tag_info fakes it), TLV, NDEF header, NDEF type, metadata region
        CHECK(mock.log.reads.size() == 4);
        CHECK(mock.log.writes.size() == 0);

        // Reset log, start tracking from new
        mock.log = {};

        REQUIRE(meta_r.has_value());
        REQUIRE(*meta_r);

        const OPTReader::TagMetadata &meta = **meta_r;
        CHECK(meta.is_valid);

        CHECK(meta.region[Region::meta].span == td::meta_span);
        CHECK(meta.region[Region::main].span == td::main_span);
        CHECK(meta.region[Region::auxiliary].span == td::aux_span);
    }

    // Read from meta region
    {
        mock.log = {};

        CHECK(reader.read_field_int32(field(MetaField::main_region_offset)) == std::unexpected(OPTReader::Error::field_not_present));
        CHECK(reader.read_field_int32(field(MetaField::aux_region_offset)) == td::aux_payload_offset);

        // The meta region should be in the cache from the read_metadata call, no extra reads should have happened
        CHECK(mock.log.reads.size() == 0);
    }

    test_standard_tag_main(reader, mock);

    // Read from aux region
    {
        mock.log = {};

        CHECK(reader.enumerate_fields(0, Region::auxiliary, fields_buffer) == std::array { (Field)AuxField::consumed_weight });
        CHECK(reader.read_field_int32(field(AuxField::consumed_weight)) == 100);

        // Expected one read reading the aux section
        CHECK(mock.log.reads.size() == 1);
    }
}

TEST_CASE("OPTReader::writing") {
    OPTBackend_Mock mock;
    OPTReader reader(mock);

    std::array<char, 128> string_buffer;
    std::array<Field, 32> fields_buffer;

    namespace td = tag_data::standard_sample_tag_with_aux;
    mock.tag_data[0] = td::data;

    CHECK(reader.read_field_int32(field(MainField::material_type)) == std::to_underlying(MaterialType::ASA));
    // Expect reads of (NOT CC - faked), TLV, NDEF header, mime type, meta region, main region
    CHECK(mock.log.reads.size() == 5);
    mock.log = {};

    CHECK(reader.read_field_int32(field(AuxField::consumed_weight)) == 100);
    // Expect read of aux region
    CHECK(mock.log.reads.size() == 1);
    mock.log = {};

    // Try writing an int while we have a different region cached
    {
        CHECK(reader.write_field_int32(field(MainField::material_type), std::to_underlying(MaterialType::PETG)) == OPTReader::WriteReport { .field_existed = true, .changed = true });
        // We had aux region cached last, so main region read is expected
        CHECK(mock.log.reads.size() == 1);
        // And one write
        REQUIRE(mock.log.writes.size() == 1);
        CHECK(mock.log.writes[0].bytes == 1);
        mock.log = {};

        CHECK(reader.read_field_int32(field(MainField::material_type)) == std::to_underlying(MaterialType::PETG));
        CHECK(mock.tag_data[0] == tag_data::write_sample_1::data);
        // save_tag_data("write_sample_1.bin", mock.tag_data[0]);

        // The write op should have updated the read cache, so we expect no reads
        CHECK(mock.log.reads.size() == 0);
    }

    // Try writing a string
    {
        CHECK(reader.read_field_string(field(MainField::material_name), string_buffer) == std::string_view("PLA Prusa Galaxy Black"));
        CHECK(reader.write_field_string(field(MainField::material_name), "PLA Kura Balaxy Klack") == OPTReader::WriteReport { .field_existed = true, .changed = true });

        CHECK(mock.log.writes.size() == 1);
        CHECK(mock.log.reads.size() == 0);
        mock.log = {};

        // Try both reads again
        CHECK(reader.read_field_int32(field(MainField::material_type)) == std::to_underlying(MaterialType::PETG));
        CHECK(reader.read_field_string(field(MainField::material_name), string_buffer) == std::string_view("PLA Kura Balaxy Klack"));
        CHECK(mock.tag_data[0] == tag_data::write_sample_2::data);
        // save_tag_data("write_sample_2.bin", mock.tag_data[0]);

        CHECK(mock.log.reads.size() == 0);
        mock.log = {};
    }

    // Try writing a field that already wasn't there
    {
        CHECK(reader.read_field_float(field(MainField::density)) == std::unexpected(OPTReader::Error::field_not_present));
        CHECK(reader.write_field_float(field(MainField::density), 1.25f) == OPTReader::WriteReport { .field_existed = false, .changed = true });
        CHECK(mock.tag_data[0] == tag_data::write_sample_3::data);
        // save_tag_data("write_sample_3.bin", mock.tag_data[0]);

        CHECK(reader.read_field_float(field(MainField::density)) == 1.25f);

        CHECK(mock.log.writes.size() == 1);
        CHECK(mock.log.reads.size() == 0);
        CHECK(mock.log.writes[0].bytes == 6);
        mock.log = {};
    }

    // Try writing into the aux region
    {
        CHECK(reader.write_field_float(field(AuxField::consumed_weight), 969.12f) == OPTReader::WriteReport { .field_existed = true, .changed = true });
        CHECK(mock.tag_data[0] == tag_data::write_sample_4::data);
        // save_tag_data("write_sample_4.bin", mock.tag_data[0]);

        CHECK_THAT(reader.read_field_float(field(AuxField::consumed_weight)).value_or(0), Catch::Matchers::WithinAbs(969.12f, 0.001f));

        CHECK(mock.log.writes.size() == 1);
        CHECK(mock.log.reads.size() == 1);
        CHECK(mock.log.writes[0].bytes == 6);
        mock.log = {};
    }

    // Try writing float that can be encoded as int
    {
        CHECK(reader.write_field_float(field(AuxField::consumed_weight), 12) == OPTReader::WriteReport { .field_existed = true, .changed = true });
        CHECK(mock.tag_data[0] == tag_data::write_sample_5::data);
        // save_tag_data("write_sample_5.bin", mock.tag_data[0]);

        CHECK(reader.read_field_float(field(AuxField::consumed_weight)) == 12);
        CHECK(reader.read_field_int32(field(AuxField::consumed_weight)) == 12);

        CHECK(mock.log.writes.size() == 1);
        CHECK(mock.log.reads.size() == 0);
        mock.log = {};
    }

    // Try writing the same value again
    {
        CHECK(reader.write_field_float(field(AuxField::consumed_weight), 12) == OPTReader::WriteReport { .field_existed = true, .changed = false });

        CHECK(mock.log.writes.size() == 0);
        CHECK(mock.log.reads.size() == 0);
        mock.log = {};
    }

    // Try writing the same value in a non-cached region
    {
        CHECK(reader.write_field_float(field(MainField::material_type), std::to_underlying(MaterialType::PETG)) == OPTReader::WriteReport { .field_existed = true, .changed = false });

        CHECK(mock.log.writes.size() == 0);
        CHECK(mock.log.reads.size() == 1);
        mock.log = {};
    }

    // Remove a field from the main region
    {
        CHECK(reader.remove_field(field(MainField::material_type)) == OPTReader::WriteReport { .field_existed = true, .changed = true });

        CHECK(mock.log.writes.size() == 1);
        CHECK(mock.log.reads.size() == 0);
        CHECK(mock.tag_data[0] == tag_data::write_sample_6::data);
        // save_tag_data("write_sample_6.bin", mock.tag_data[0]);
        mock.log = {};

        CHECK(reader.read_field_float(field(MainField::material_type)) == std::unexpected(OPTReader::Error::field_not_present));
        CHECK(reader.remove_field(field(MainField::material_type)) == OPTReader::WriteReport { .field_existed = false, .changed = false });
        CHECK(mock.log.reads.size() == 0);
    }

    // Remove a field from the aux region
    {
        CHECK(reader.remove_field(field(AuxField::consumed_weight)) == OPTReader::WriteReport { .field_existed = true, .changed = true });

        CHECK(mock.log.writes.size() == 1);
        CHECK(mock.log.reads.size() == 1);
        CHECK(mock.tag_data[0] == tag_data::write_sample_7::data);
        // save_tag_data("write_sample_7.bin", mock.tag_data[0]);
        mock.log = {};

        CHECK(reader.read_field_float(field(AuxField::consumed_weight)) == std::unexpected(OPTReader::Error::field_not_present));
        CHECK(reader.remove_field(field(AuxField::consumed_weight)) == OPTReader::WriteReport { .field_existed = false, .changed = false });
        CHECK(reader.enumerate_fields(0, Region::auxiliary, fields_buffer) == std::span<Field> {});

        CHECK(mock.log.reads.size() == 0);
    }

    // Try writing bytes
    {
        CHECK(reader.write_field_string(field(MainField::brand_specific_instance_id), "12") == OPTReader::WriteReport { .field_existed = true, .changed = true });
        CHECK(mock.tag_data[0] == tag_data::write_sample_8::data);
        mock.log = {};
    }

    // Try writing tags
    {
        std::array<uint16_t, 8> tags_buffer;
        auto r = reader.read_field_uint16_array(field(MainField::tags), tags_buffer);
        REQUIRE(r.has_value());

        size_t cnt = r->size();
        REQUIRE(cnt < tags_buffer.size());

        tags_buffer[cnt++] = (uint16_t)MaterialTag::abrasive;

        CHECK(reader.write_field_uint16_array(field(MainField::material_name), std::span(tags_buffer.data(), cnt)) == OPTReader::WriteReport { .field_existed = true, .changed = true });

        CHECK(mock.log.writes.size() == 1);
        mock.log = {};
    }
}

TEST_CASE("OPTReader::edge_cases") {
    OPTBackend_Mock mock;
    OPTReader reader(mock);

    SECTION("Try writing a string that definitely doesn't fit into the memory") {
        mock.tag_data[0] = tag_data::standard_sample_tag_with_aux::data;

        std::vector<char> str;
        str.resize(300);
        std::ranges::fill(str, 'a');

        CHECK(reader.write_field_string(field(MainField::material_name), std::string_view(str.data(), str.size())) == std::unexpected(OPTReader::Error::data_too_big));

        str.resize(200);
        CHECK(reader.write_field_string(field(MainField::material_name), std::string_view(str.data(), str.size())) == std::unexpected(OPTReader::Error::data_too_big));

        CHECK(mock.log.writes.size() == 0);
    }

    SECTION("Enumerate fields with a small buffer") {
        mock.tag_data[0] = tag_data::standard_sample_tag_with_aux::data;

        std::array<Field, 7> fields_buffer;
        CHECK(reader.enumerate_fields(0, Region::main, fields_buffer) == std::unexpected(OPTReader::Error::data_too_big));
    }

    SECTION("Tags with invalid metadata") {
        SECTION("Tag with main section outside of the tag itself") {
            mock.tag_data[0] = tag_data::corrupt_tag_1::data;
        }

        SECTION("Tag with main section bigger than the payload") {
            mock.tag_data[0] = tag_data::corrupt_tag_2::data;
        }

        CHECK(reader.read_field_int32(field(MainField::brand_name)) == std::unexpected(OPTReader::Error::tag_invalid));

        // Expecting reads of (NOT CC - faked), TLV, NDEF header, ID and meta region
        CHECK(mock.log.reads.size() == 4);
        mock.log = {};

        // The tag should be marked as invalid in the cache and we shouldn't be getting any reads
        CHECK(reader.read_field_bool(field(AuxField::consumed_weight)) == std::unexpected(OPTReader::Error::tag_invalid));
        CHECK(reader.write_field_int32(field(MainField::brand_name), 0) == std::unexpected(OPTReader::Error::tag_invalid));
        CHECK(mock.log.reads.size() == 0);
        CHECK(mock.log.writes.size() == 0);
    }

    SECTION("Tags with a different mime type") {
        mock.tag_data[0] = tag_data::wrong_mime::data;
        mock.tag_data[1] = tag_data::wrong_mime_2::data;
        mock.tag_data[2] = tag_data::standard_sample_tag::data;

        CHECK(reader.read_field_int32(field(MainField::brand_name, 0)) == std::unexpected(OPTReader::Error::tag_invalid));
        UNSCOPED_INFO("Expecting reads of a TLV and NDEF headers (NOT CC - faked). Different MIME type length, so we don't even don't need to read it");
        CHECK(mock.log.reads.size() == 2);
        mock.log = {};

        CHECK(reader.read_field_float(field(MainField::brand_name, 1)) == std::unexpected(OPTReader::Error::tag_invalid));
        UNSCOPED_INFO("Expecting reads of (NOT CC - faked), TLV, NDEF header + mime ID");
        CHECK(mock.log.reads.size() == 3);
        mock.log = {};

        CHECK(reader.read_field_int32(field(MainField::material_type, 2)) == std::to_underlying(MaterialType::ASA));
        UNSCOPED_INFO("Read (NOT CC - faked), TLV, NDEF header, mime type, metadata, main data");
        CHECK(mock.log.reads.size() == 5);
        mock.log = {};

        {
            INFO("Information that the tags are invalid should be stored in the cache");
            CHECK(reader.read_field_int32(field(MainField::material_type, 0)) == std::unexpected(OPTReader::Error::tag_invalid));
            CHECK(mock.log.reads.size() == 0);

            CHECK(reader.read_field_int32(field(MainField::material_type, 1)) == std::unexpected(OPTReader::Error::tag_invalid));
            CHECK(mock.log.reads.size() == 0);
            mock.log = {};
        }

        {
            INFO("Invalidating tag 1 should result in the tag being re-read when requested");
            reader.invalidate_cache(1);

            CHECK(reader.read_field_int32(field(MainField::material_type, 0)) == std::unexpected(OPTReader::Error::tag_invalid));
            CHECK(mock.log.reads.size() == 0);

            CHECK(reader.read_field_int32(field(MainField::material_type, 1)) == std::unexpected(OPTReader::Error::tag_invalid));
            UNSCOPED_INFO("Should read (NOT CC - faked) TLV, NDEF header & mime type");
            CHECK(mock.log.reads.size() == 3);
            mock.log = {};
        }
    }

    SECTION("Tag with a malformed section") {
        std::array<char, 128> string_buffer;

        namespace td = tag_data::tag_with_big_meta_section;
        auto tag_data = td::data;
        std::fill(tag_data.begin() + 96, tag_data.end(), std::byte('\xbf')); // bf - indefinite container open
        mock.tag_data[0] = tag_data;

        {
            INFO("Reads in the non-damaged part - should return values still");
            CHECK(reader.read_field_int32(field(MetaField::main_region_offset)) == td::main_payload_offset);
            CHECK(mock.log.reads.size() == 4);
            mock.log = {};

            CHECK(reader.read_field_string(field(MainField::brand_name), string_buffer) == std::string_view("Prusament"));
            CHECK(mock.log.reads.size() == 1);
            mock.log = {};
        }

        {
            INFO("Reads in the damaged part - should return error");
            CHECK(reader.read_field_int32(field(MainField::transmission_distance)) == std::unexpected(OPTReader::Error::region_corrupt));
        }

        {
            INFO("Writing to the damaged part should fail without any writes");
            CHECK(reader.write_field_float(field(MainField::transmission_distance), 18) == std::unexpected(OPTReader::Error::region_corrupt));
            CHECK(mock.log.reads.size() == 0); // Should have been cached
            CHECK(mock.log.writes.size() == 0);
            mock.log = {};
        }
    }

    SECTION("Tag without the container open") {
        namespace td = tag_data::empty_tag_with_big_meta_section;
        auto tag_data = td::data;
        mock.tag_data[0] = tag_data;

        const auto main_region_span = (**reader.read_metadata(0)).main_region().span;

        // Zero out the whole main region - that means that there is no cbor container tag at the beginning
        std::fill(tag_data.begin() + main_region_span.offset, tag_data.begin() + main_region_span.offset + main_region_span.size, std::byte(0));

        mock.tag_data[0] = tag_data;
        reader.invalidate_cache(0);

        // Meta region should be okay
        CHECK(reader.read_field_int32(field(MetaField::main_region_offset)) == td::main_payload_offset);

        // Main region should return corrupt
        CHECK(reader.read_field_int32(field(MainField::brand_name)) == std::unexpected(OPTReader::Error::region_corrupt));

        // Meta region should be still okay
        CHECK(reader.read_field_int32(field(MetaField::main_region_offset)) == td::main_payload_offset);

        // Writing to the main region should fail
        CHECK(reader.write_field_float(field(MainField::transmission_distance), 18) == std::unexpected(OPTReader::Error::region_corrupt));
    }

    SECTION("Minimal meta section") {
        namespace td = tag_data::empty_tag_with_minimal_meta_section;
        mock.tag_data[0] = td::data;

        auto meta_r = reader.read_metadata(0);
        REQUIRE(meta_r.has_value());

        const auto &meta = **meta_r;
        CHECK(meta.is_valid);

        CHECK(meta.region[Region::meta].span == td::meta_span);
        CHECK(meta.region[Region::main].span == td::main_span);
        CHECK(!meta.region[Region::auxiliary].is_present());
    }

    SECTION("Big meta section") {
        namespace td = tag_data::empty_tag_with_big_meta_section;
        mock.tag_data[0] = td::data;

        auto meta_r = reader.read_metadata(0);
        REQUIRE(meta_r.has_value());

        const auto &meta = **meta_r;
        CHECK(meta.is_valid);

        CHECK(meta.region[Region::meta].span == td::meta_span);
        CHECK(meta.region[Region::main].span == td::main_span);
        CHECK(meta.region[Region::auxiliary].span == td::aux_span);
    }

    SECTION("Disallow writing to the meta section") {
        mock.tag_data[0] = tag_data::standard_sample_tag_with_aux::data;
        CHECK(reader.write_field_int32(field(MetaField::aux_region_offset), 0) == std::unexpected(OPTReader::Error::write_protected));
    }

    SECTION("Disallow writing to the meta section") {
        mock.tag_data[0] = tag_data::standard_sample_tag_with_aux::data;
        CHECK(reader.write_field_int32(field(MetaField::aux_region_offset), 0) == std::unexpected(OPTReader::Error::write_protected));
    }
}

TEST_CASE("OPTReader::caching") {
    OPTBackend_Mock mock;
    OPTReader reader(mock);
    for (size_t i = 0; i < OPTReader::metadata_cache_capacity + 2; i++) {
        mock.tag_data[(TagID)i] = tag_data::standard_sample_tag_with_aux::data;
    }

    const auto check_full_read = [&](TagID tag) {
        INFO("Full read " << tag);

        auto meta_r = reader.read_metadata(tag);
        volatile auto rr = meta_r;
        CHECK(meta_r.has_value());

        // Expecting reads of (NOT CC - faked), TLV, NDEF header, ID and meta region
        CHECK(mock.log.reads.size() == 4);
        for (const auto &read : mock.log.reads) {
            CHECK(read.tag == tag);
        }
        mock.log = {};
    };

    const auto check_no_read = [&](TagID tag) {
        INFO("No read " << tag);

        auto meta_r = reader.read_metadata(tag);
        CHECK(meta_r.has_value());

        CHECK(mock.log.reads.size() == 0);
        mock.log = {};
    };

    for (size_t i = 0; i < OPTReader::metadata_cache_capacity; i++) {
        INFO("Fill the cache");
        check_full_read(i);
    }

    for (size_t i = 0; i < OPTReader::metadata_cache_capacity; i++) {
        INFO("Read again through all items that should be in the cache - no reads should be needed for reading metadata");
        check_no_read(i);
    }

    {
        INFO("Now read another chip, exceeding the capacity");
        check_full_read(OPTReader::metadata_cache_capacity);
    }

    {
        INFO("Reading again the same should result in no reads");
        check_no_read(OPTReader::metadata_cache_capacity);
    }

    {
        INFO("But the oldest-accessed tag should have been thrown out of the cache");
        INFO("Now we should have tag 0 replacing tag 1");
        check_full_read(0);
        check_no_read(0);
    }

    {
        INFO("Tag 2 should be in the cache still");
        check_no_read(2);
        check_no_read(0);
        check_no_read(OPTReader::metadata_cache_capacity);
    }

    {
        INFO("Tag 1 should be out of the cache now. Reading it should replace tag 2");
        check_full_read(1);
        check_full_read(3);
    }
}

TEST_CASE("OPTReader::not_first_ndef_record") {
    OPTBackend_Mock mock;
    OPTReader reader(mock);

    namespace td = tag_data::sample_tag_with_uri;
    mock.tag_data[0] = td::data;

    // Verify metadata structure
    {
        auto meta_r = reader.read_metadata(0);

        // Expecting three reads - (NOT CC - faked), TLV, URI NDEF header, OpenPrintTag NDEF header, NDEF type, metadata region
        CHECK(mock.log.reads.size() == 5);
        CHECK(mock.log.writes.size() == 0);

        // Reset log, start tracking from new
        mock.log = {};

        REQUIRE(meta_r.has_value());
        REQUIRE(*meta_r);

        const OPTReader::TagMetadata &meta = **meta_r;
        CHECK(meta.is_valid);

        CHECK(meta.region[Region::meta].span == td::meta_span);
        CHECK(meta.region[Region::main].span == td::main_span);
        CHECK(meta.region[Region::auxiliary].span == td::aux_span);
    }
}

TEST_CASE("OPTReader::regression_1") {
    OPTBackend_Mock mock;
    OPTReader reader(mock);

    namespace td = tag_data::regression_1;
    mock.tag_data[0] = td::data;

    // Regression test for a bug traced to a nanocbor implementation (BFW-936)
    CHECK(reader.read_field_float(TagField { .tag = 0, .section = Section::main, .field = 999 }) == std::unexpected(OPTReader::Error::field_not_present));
}

TEST_CASE("UncheckedPayloadPos") {
    constexpr UncheckedPayloadPos unchecked_zero = 0;
    constexpr UncheckedPayloadPos unchecked_max = 0xFFFF;

    STATIC_REQUIRE(unchecked_zero.checked() == PayloadPos { 0 });
    STATIC_REQUIRE(unchecked_max.checked() == PayloadPos { 0xFFFF });
    STATIC_REQUIRE(!(unchecked_max + 1).checked().has_value());
    STATIC_REQUIRE(!(unchecked_zero - 1).checked().has_value());

    // Leaves the range and comes back
    STATIC_REQUIRE((unchecked_max + 2 - 4).checked() == PayloadPos { 0xFFFD });

    STATIC_REQUIRE(UncheckedPayloadPos(PayloadPos { 1234 }).checked() == PayloadPos { 1234 });
    STATIC_REQUIRE(UncheckedPayloadPos(uint8_t { 200 }).checked() == PayloadPos { 200 });

    // Negative constants are representable, but not valid positions
    constexpr UncheckedPayloadPos negative = -4;
    STATIC_REQUIRE(!negative.checked().has_value());

    // Constant evaluation rejects signed overflow, so this proves there's none
    constexpr UncheckedPayloadPos doubled = [] {
        UncheckedPayloadPos result = 0xFFFF;
        for (int i = 0; i < 64; i++) {
            result = result + result;
        }
        return result;
    }();
    STATIC_REQUIRE(doubled > unchecked_max);
    STATIC_REQUIRE(doubled + doubled == doubled);
    STATIC_REQUIRE(!doubled.checked().has_value());

    // Constants beyond the saturation limit are clamped as well
    STATIC_REQUIRE(UncheckedPayloadPos(std::numeric_limits<std::intmax_t>::max()) == doubled);

    // The negative direction saturates as well
    constexpr UncheckedPayloadPos negative_saturated = unchecked_zero - doubled - doubled;
    STATIC_REQUIRE(negative_saturated < unchecked_zero);
    STATIC_REQUIRE(negative_saturated - doubled == negative_saturated);
    STATIC_REQUIRE(!negative_saturated.checked().has_value());
}

TEST_CASE("UncheckedPayloadSpan") {
    constexpr UncheckedPayloadSpan span { .offset = 4, .size = 4 };

    STATIC_REQUIRE(span.contains({ .offset = 4, .size = 4 }));
    STATIC_REQUIRE(span.contains({ .offset = 5, .size = 2 }));
    STATIC_REQUIRE(!span.contains({ .offset = 5, .size = 4 }));

    // Negative size, ending within the span
    STATIC_REQUIRE(!span.contains(UncheckedPayloadSpan::from_offset_end(6, 2)));

    STATIC_REQUIRE(UncheckedPayloadSpan { .offset = 4, .size = 8 }.checked() == PayloadSpan { .offset = 4, .size = 8 });

    // Ends exactly at the limit
    STATIC_REQUIRE(UncheckedPayloadSpan { .offset = 0xFFF0, .size = 0xF }.checked() == PayloadSpan { .offset = 0xFFF0, .size = 0xF });

    // End past the 16-bit range
    STATIC_REQUIRE(!UncheckedPayloadSpan { .offset = 0xFFF0, .size = 0x11 }.checked().has_value());

    // Negative size
    STATIC_REQUIRE(!UncheckedPayloadSpan::from_offset_end(6, 2).checked().has_value());
}

TEST_CASE("PayloadSpan::contains") {
    constexpr PayloadSpan span { .offset = 4, .size = 4 };

    STATIC_REQUIRE(span.contains({ .offset = 5, .size = 2 }));

    // End past the 16-bit range must not wrap around
    STATIC_REQUIRE(!span.contains({ .offset = 0xFFFC, .size = 8 }));
}

namespace {

ByteString to_byte_string(const std::vector<uint8_t> &bytes) {
    ByteString result;
    for (const uint8_t b : bytes) {
        result.push_back(std::byte { b });
    }
    return result;
}

/// Builds a tag consisting of one NDEF TLV with one OpenPrintTag record, whose payload is the given meta region (padded to the maximum meta region size).
/// The tag starts with a placeholder for the capability container, the TLV area starts after it.
ByteString make_minimal_tag(const std::vector<uint8_t> &meta_region) {
    static constexpr std::string_view mime_type = OPTReader::Params {}.mime_type;
    static constexpr size_t cc_size = 4;
    static constexpr uint8_t record_header = 0x80 /* message begin */ | 0x40 /* message end */ | 0x10 /* short record */ | 0x02 /* MIME type */;

    std::vector<uint8_t> payload = meta_region;
    payload.resize(OPTReader::max_meta_region_size);

    std::vector<uint8_t> tag(cc_size, 0);
    const size_t record_size = 3 + mime_type.size() + payload.size();
    tag.push_back(0x03); // NDEF TLV
    tag.push_back(static_cast<uint8_t>(record_size));
    tag.push_back(record_header);
    tag.push_back(static_cast<uint8_t>(mime_type.size()));
    tag.push_back(static_cast<uint8_t>(payload.size()));
    tag.insert(tag.end(), mime_type.begin(), mime_type.end());
    tag.insert(tag.end(), payload.begin(), payload.end());

    return to_byte_string(tag);
}

} // namespace

TEST_CASE("OPTReader::explicit_main_region") {
    OPTBackend_Mock mock;
    OPTReader reader(mock);

    SECTION("Region inside of the payload") {
        // { main_region_offset: 16, main_region_size: 16 }
        mock.tag_data[0] = make_minimal_tag({ 0xA2, 0x00, 0x10, 0x01, 0x10 });

        auto meta_r = reader.read_metadata(0);
        REQUIRE(meta_r.has_value());
        REQUIRE(*meta_r != nullptr);

        // The payload starts after the capability container, TLV header, record header and MIME type
        CHECK((*meta_r)->region[Region::main].span == PayloadSpan { .offset = 37 + 16, .size = 16 });
    }

    SECTION("Region reaching past the payload") {
        // { main_region_offset: 16, main_region_size: 0xFFF0 } - the region ends exactly at 0x10000 relative to the payload
        mock.tag_data[0] = make_minimal_tag({ 0xA2, 0x00, 0x10, 0x01, 0x19, 0xFF, 0xF0 });

        CHECK(reader.read_metadata(0) == std::unexpected(OPTReader::Error::tag_invalid));
    }

    SECTION("Region offset past the payload") {
        // { main_region_offset: 8, main_region_size: 8, aux_region_offset: 64 } - the deduced aux size is negative, its end matches the payload end
        mock.tag_data[0] = make_minimal_tag({ 0xA3, 0x00, 0x08, 0x01, 0x08, 0x02, 0x18, 0x40 });

        CHECK(reader.read_metadata(0) == std::unexpected(OPTReader::Error::tag_invalid));
    }
}

TEST_CASE("OPTReader::malformed_ndef_structure") {
    OPTBackend_Mock mock;
    OPTReader reader(mock);

    SECTION("Tag smaller than the TLV area start") {
        mock.tag_data[0] = to_byte_string({ 0, 0 });

        CHECK(reader.read_metadata(0) == std::unexpected(OPTReader::Error::tag_invalid));
        CHECK(mock.log.reads.empty());
    }

    SECTION("TLV length pushing the position past the 16-bit range") {
        // Non-NDEF TLV with a 0xFFFC length
        mock.tag_data[0] = to_byte_string({ 0, 0, 0, 0, 0x00, 0xFF, 0xFF, 0xFC, 0, 0, 0, 0, 0, 0, 0, 0 });

        CHECK(reader.read_metadata(0) == std::unexpected(OPTReader::Error::tag_invalid));
    }

    SECTION("Record with a huge payload length") {
        // Not the last record, 4 B payload length of 0xFFFFFFFA. The TLV value is padded by one byte,
        // because the reader reads the full 7 B record header.
        mock.tag_data[0] = to_byte_string({ 0, 0, 0, 0, 0x03, 0x07, 0x82, 0x00, 0xFF, 0xFF, 0xFF, 0xFA, 0x00 });

        CHECK(reader.read_metadata(0) == std::unexpected(OPTReader::Error::tag_invalid));
    }

    SECTION("NDEF TLV value reaching past the TLV area") {
        mock.tag_data[0] = to_byte_string({ 0, 0, 0, 0, 0x03, 0x20, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 });

        CHECK(reader.read_metadata(0) == std::unexpected(OPTReader::Error::tag_invalid));
        // Only the TLV header is read, the record is not looked at
        CHECK(mock.log.reads.size() == 1);
    }

    SECTION("Record reaching past the NDEF message") {
        mock.tag_data[0] = make_minimal_tag({ 0xA0 });
        mock.tag_data[0][5] = std::byte(static_cast<uint8_t>(mock.tag_data[0][5]) - 1); // NDEF TLV length

        CHECK(reader.read_metadata(0) == std::unexpected(OPTReader::Error::tag_invalid));
    }
}

TEST_CASE("OPTReader::failed_read_drops_read_buffer") {
    OPTBackend_Mock mock;
    OPTReader reader(mock);

    namespace td = tag_data::standard_sample_tag_with_aux;
    mock.tag_data[0] = td::data;
    mock.tag_data[1] = td::data;
    const auto material_type = reader.read_field_int32(field(MainField::material_type));
    REQUIRE(material_type.has_value());

    SECTION("Same tag, other span") {
        REQUIRE(reader.read_field_int32(field(MetaField::aux_region_offset)) == td::aux_payload_offset);

        mock.read_failure = { .damaged_bytes = 16 };
        CHECK(reader.read_field_int32(field(MainField::material_type)) == std::unexpected(OPTReader::Error::other));

        mock.log = {};
        CHECK(reader.read_field_int32(field(MetaField::aux_region_offset)) == td::aux_payload_offset);
        CHECK(mock.log.reads.size() == 1);
    }

    SECTION("Other tag") {
        // Its metadata reads would move the read buffer to tag 1 before the failing read otherwise
        REQUIRE(reader.read_metadata(1).has_value());
        REQUIRE(reader.read_field_int32(field(MainField::material_type, 0)) == material_type);

        mock.read_failure = { .damaged_bytes = 16 };
        CHECK(reader.read_field_int32(field(MainField::material_type, 1)) == std::unexpected(OPTReader::Error::other));

        mock.log = {};
        CHECK(reader.read_field_int32(field(MainField::material_type, 0)) == material_type);
        CHECK(mock.log.reads.size() == 1);
    }

    SECTION("Metadata retry") {
        // The TLV read goes first, the NDEF header read fails
        mock.read_failure = { .reads_before = 1, .damaged_bytes = 2 };
        CHECK(reader.read_metadata(1) == std::unexpected(OPTReader::Error::other));

        const auto metadata = reader.read_metadata(1);
        REQUIRE(metadata.has_value());
        CHECK((**metadata).is_valid);
    }
}
