/// @file
#include <connect/tls/certificate.h>

#include <catch2/catch_test_macros.hpp>
#include <mbedtls/x509_crt.h>

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <span>
#include <string_view>
#include <vector>

namespace {

using Bytes = std::vector<uint8_t>;

void append(Bytes &dst, const Bytes &src) {
    dst.insert(dst.end(), src.begin(), src.end());
}

Bytes concat(std::initializer_list<Bytes> parts) {
    Bytes result;
    for (const Bytes &part : parts) {
        append(result, part);
    }
    return result;
}

Bytes tlv(uint8_t tag, const Bytes &content) {
    Bytes result { tag };
    const size_t len = content.size();
    if (len < 0x80) {
        result.push_back(len);
    } else if (len < 0x100) {
        result.insert(result.end(), { 0x81, static_cast<uint8_t>(len) });
    } else {
        result.insert(result.end(), { 0x82, static_cast<uint8_t>(len >> 8), static_cast<uint8_t>(len) });
    }
    append(result, content);
    return result;
}

Bytes sequence(const Bytes &content) {
    return tlv(0x30, content);
}

Bytes text(uint8_t tag, const char *str) {
    const std::string_view view { str };
    return tlv(tag, Bytes(view.begin(), view.end()));
}

const Bytes SIG_ALG = sequence({ 0x06, 0x08, 0x2A, 0x86, 0x48, 0xCE, 0x3D, 0x04, 0x03, 0x02 });

// P-256 generator, a valid point on the curve
const Bytes PUBLIC_KEY_POINT {
    0x00, 0x04,
    0x6B, 0x17, 0xD1, 0xF2, 0xE1, 0x2C, 0x42, 0x47, 0xF8, 0xBC, 0xE6, 0xE5, 0x63, 0xA4, 0x40, 0xF2,
    0x77, 0x03, 0x7D, 0x81, 0x2D, 0xEB, 0x33, 0xA0, 0xF4, 0xA1, 0x39, 0x45, 0xD8, 0x98, 0xC2, 0x96,
    0x4F, 0xE3, 0x42, 0xE2, 0xFE, 0x1A, 0x7F, 0x9B, 0x8E, 0xE7, 0xEB, 0x4A, 0x7C, 0x0F, 0x9E, 0x16,
    0x2B, 0xCE, 0x33, 0x57, 0x6B, 0x31, 0x5E, 0xCE, 0xCB, 0xB6, 0x40, 0x68, 0x37, 0xBF, 0x51, 0xF5
};

/// Minimal X.509 v3 certificate with a critical basicConstraints extension
/// carrying the given raw extension value.
Bytes certificate_with_basic_constraints(const Bytes &basic_constraints_value) {
    const Bytes name = sequence(tlv(0x31, sequence(concat({
                                              { 0x06, 0x03, 0x55, 0x04, 0x03 },
                                              text(0x0c, "test"),
                                          }))));
    const Bytes validity = sequence(concat({ text(0x17, "250101000000Z"), text(0x17, "350101000000Z") }));
    const Bytes key_algorithm = sequence(concat({
        { 0x06, 0x07, 0x2A, 0x86, 0x48, 0xCE, 0x3D, 0x02, 0x01 },
        { 0x06, 0x08, 0x2A, 0x86, 0x48, 0xCE, 0x3D, 0x03, 0x01, 0x07 },
    }));
    const Bytes public_key_info = sequence(concat({ key_algorithm, tlv(0x03, PUBLIC_KEY_POINT) }));
    const Bytes extension = sequence(concat({
        { 0x06, 0x03, 0x55, 0x1D, 0x13 },
        { 0x01, 0x01, 0xFF },
        tlv(0x04, basic_constraints_value),
    }));
    const Bytes tbs = sequence(concat({
        { 0xA0, 0x03, 0x02, 0x01, 0x02 },
        { 0x02, 0x01, 0x01 },
        SIG_ALG,
        name,
        validity,
        name,
        public_key_info,
        tlv(0xA3, sequence(extension)),
    }));
    return sequence(concat({ tbs, SIG_ALG, tlv(0x03, { 0x00, 0xDE, 0xAD, 0xBE, 0xEF }) }));
}

/// RAII wrapper so the certificate is freed on any exit path.
class ParsedCertificate {
public:
    ParsedCertificate() {
        mbedtls_x509_crt_init(&crt);
    }
    ParsedCertificate(const ParsedCertificate &) = delete;
    ParsedCertificate &operator=(const ParsedCertificate &) = delete;
    ~ParsedCertificate() {
        mbedtls_x509_crt_free(&crt);
    }

    int parse(std::span<const unsigned char> der) {
        return mbedtls_x509_crt_parse_der(&crt, der.data(), der.size());
    }

    mbedtls_x509_crt crt;
};

int parse_basic_constraints(ParsedCertificate &cert, const Bytes &value) {
    const Bytes der = certificate_with_basic_constraints(value);
    return cert.parse(der);
}

} // namespace

TEST_CASE("basicConstraints parsing", "[mbedtls]") {
    ParsedCertificate cert;

    SECTION("CA") {
        REQUIRE(parse_basic_constraints(cert, { 0x30, 0x03, 0x01, 0x01, 0xFF }) == 0);
        CHECK(cert.crt.ca_istrue == 1);
    }

    SECTION("Empty sequence is not a CA") {
        REQUIRE(parse_basic_constraints(cert, { 0x30, 0x00 }) == 0);
        CHECK(cert.crt.ca_istrue == 0);
    }

    SECTION("Explicit FALSE is not a CA") {
        REQUIRE(parse_basic_constraints(cert, { 0x30, 0x03, 0x01, 0x01, 0x00 }) == 0);
        CHECK(cert.crt.ca_istrue == 0);
    }

    SECTION("CA with path length") {
        REQUIRE(parse_basic_constraints(cert, { 0x30, 0x06, 0x01, 0x01, 0xFF, 0x02, 0x01, 0x00 }) == 0);
        CHECK(cert.crt.ca_istrue == 1);
        // mbedTLS stores pathLen + 1
        CHECK(cert.crt.max_pathlen == 1);
    }

    SECTION("INTEGER in place of the cA BOOLEAN is rejected") {
        CHECK(parse_basic_constraints(cert, { 0x30, 0x03, 0x02, 0x01, 0x05 }) != 0);
        CHECK(parse_basic_constraints(cert, { 0x30, 0x03, 0x02, 0x01, 0x00 }) != 0);
    }

    SECTION("Data past the SEQUENCE is rejected") {
        CHECK(parse_basic_constraints(cert, { 0x30, 0x00, 0x01, 0x01, 0xFF }) != 0);
        CHECK(parse_basic_constraints(cert, { 0x30, 0x03, 0x01, 0x01, 0xFF, 0x02, 0x01, 0x00 }) != 0);
    }

    SECTION("SEQUENCE overrunning the extension is rejected") {
        CHECK(parse_basic_constraints(cert, { 0x30, 0x05, 0x01, 0x01, 0xFF }) != 0);
    }
}

TEST_CASE("Built-in certificates parse as CAs", "[mbedtls]") {
    for (const std::span<const unsigned char> der : certificates) {
        ParsedCertificate cert;
        REQUIRE(cert.parse(der) == 0);
        CHECK(cert.crt.ca_istrue == 1);
    }
}
