#pragma once

#include <cctype>
#include <charconv>
#include <cstdint>
#include <optional>
#include <string_view>

namespace m862_parse {

struct ParsedM862 {
    bool has_q = false;
    std::optional<uint8_t> tool;
    std::optional<std::string_view> p_str;
};

/// Strips leading and trailing whitespace from a string view.
inline std::string_view trim(std::string_view sv) {
    while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.front()))) {
        sv.remove_prefix(1);
    }
    while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.back()))) {
        sv.remove_suffix(1);
    }
    return sv;
}

/// Compares a string view and a null-terminated string case-insensitively.
inline bool iequals(std::string_view a, const char *b) {
    for (char c : a) {
        if (*b == '\0' || std::toupper(static_cast<unsigned char>(c)) != std::toupper(static_cast<unsigned char>(*b))) {
            return false;
        }
        ++b;
    }
    return *b == '\0';
}

/// Parses common M862.x command arguments (Q, T<n>, and string-valued P) directly from
/// a Marlin command string (e.g. parser.command_ptr), respecting double-quoted strings
/// so letters inside P"..." (such as 'T' or 'Q') are never misinterpreted as separate
/// G-code parameters.
inline ParsedM862 parse_string_p_command(std::string_view cmd) {
    ParsedM862 result;

    const auto skip_ws = [&]() {
        while (!cmd.empty() && std::isspace(static_cast<unsigned char>(cmd.front()))) {
            cmd.remove_prefix(1);
        }
    };

    // Skip leading whitespace and the command token itself (e.g. "M862.3")
    skip_ws();
    while (!cmd.empty() && !std::isspace(static_cast<unsigned char>(cmd.front())) && cmd.front() != ';') {
        cmd.remove_prefix(1);
    }

    while (true) {
        skip_ws();
        if (cmd.empty() || cmd.front() == ';') {
            break;
        }

        const char letter = static_cast<char>(std::toupper(static_cast<unsigned char>(cmd.front())));
        cmd.remove_prefix(1);

        if (letter == 'Q') {
            if (!cmd.empty() && std::isdigit(static_cast<unsigned char>(cmd.front()))) {
                unsigned val = 0;
                const auto [ptr, ec] = std::from_chars(cmd.data(), cmd.data() + cmd.size(), val);
                if (ec == std::errc {}) {
                    result.has_q = (val != 0);
                    cmd.remove_prefix(static_cast<size_t>(ptr - cmd.data()));
                    continue;
                }
            }
            result.has_q = true;
            continue;
        }

        if (letter == 'T') {
            const auto saved = cmd;
            skip_ws();
            unsigned val = 0;
            const auto [ptr, ec] = std::from_chars(cmd.data(), cmd.data() + cmd.size(), val);
            if (ec == std::errc {} && val <= 255) {
                result.tool = static_cast<uint8_t>(val);
                cmd.remove_prefix(static_cast<size_t>(ptr - cmd.data()));
            } else {
                cmd = saved;
            }
            continue;
        }

        if (letter == 'P') {
            const auto after_p = cmd;
            skip_ws();
            if (!cmd.empty() && cmd.front() == '"') {
                cmd.remove_prefix(1);
                const size_t close = cmd.find('"');
                if (close != std::string_view::npos) {
                    result.p_str = cmd.substr(0, close);
                    cmd.remove_prefix(close + 1);
                } else {
                    const size_t semi = cmd.find(';');
                    result.p_str = (semi != std::string_view::npos) ? cmd.substr(0, semi) : cmd;
                    break;
                }
                continue;
            }

            // Accept attached unquoted values (e.g. P6.1.3, PMK4S, PPLA) or space-separated
            // numeric-leading version strings (e.g. "M862.4 P 6.1.3"), without swallowing
            // a following parameter token like T0 or Q after a bare P.
            const bool attached = !after_p.empty() && !std::isspace(static_cast<unsigned char>(after_p.front())) && after_p.front() != ';';
            const bool spaced_numeric = !cmd.empty() && std::isdigit(static_cast<unsigned char>(cmd.front()));
            if (attached || spaced_numeric) {
                if (attached) {
                    cmd = after_p;
                }
                size_t len = 0;
                while (len < cmd.size() && !std::isspace(static_cast<unsigned char>(cmd[len])) && cmd[len] != ';') {
                    ++len;
                }
                result.p_str = cmd.substr(0, len);
                cmd.remove_prefix(len);
            } else {
                cmd = after_p;
            }
            continue;
        }

        // Unknown parameter: skip its attached value (quoted or non-whitespace)
        if (!cmd.empty() && cmd.front() == '"') {
            cmd.remove_prefix(1);
            const size_t close = cmd.find('"');
            if (close != std::string_view::npos) {
                cmd.remove_prefix(close + 1);
            } else {
                break;
            }
        } else {
            while (!cmd.empty() && !std::isspace(static_cast<unsigned char>(cmd.front())) && cmd.front() != ';') {
                cmd.remove_prefix(1);
            }
        }
    }

    return result;
}

} // namespace m862_parse
