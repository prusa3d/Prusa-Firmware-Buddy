#include "gcode_reader_plaintext.hpp"

#include "lang/i18n.h"
#include <errno.h> // for EAGAIN
#include <filename_type.hpp>
#include <sys/stat.h>
#include <array>
#include <cinttypes>
#include <limits>
#include <bsod/bsod.h>
#include <utils/byte_utils.hpp>

namespace {

void append_thumbnail_candidate(const GcodeBuffer::String &line, std::array<char, 82> &candidate, size_t &length, bool &active, bool line_start) {
    if (line_start) {
        length = 0;
        active = true;
    }
    if (!active) {
        return;
    }

    for (auto it = line.begin; it != line.end; ++it) {
        const char c = *it;
        if (c == ' ' || c == '\t') {
            if (length == 0 || candidate[length - 1] == ' ') {
                continue;
            }
        }
        if (length >= candidate.size() - 1) {
            active = false;
            break;
        }
        candidate[length++] = c == '\t' ? ' ' : c;
    }
    candidate[length] = '\0';
}

} // namespace

PlainGcodeReader::PlainGcodeReader(unique_file_ptr &&f, const struct stat &stat_info)
    : GcodeReaderCommon(std::move(f), stat_info.st_size) {
    this->ptr_stream_getc = static_cast<stream_getc_type>(&PlainGcodeReader::stream_getc_impl);
    file_size = stat_info.st_size;
}

bool PlainGcodeReader::stream_metadata_start([[maybe_unused]] const Index *index) {
    debug_assert(index == nullptr || !index->indexed());
    bool success = fseek(file.get(), 0, SEEK_SET) == 0;
    stream_mode_ = success ? StreamMode::metadata : StreamMode::none;
    gcodes_in_metadata = 0;
    return success;
}

IGcodeReader::Result_t PlainGcodeReader::stream_gcode_start(uint32_t offset, bool ignore_crc, [[maybe_unused]] const Index *index) {
    debug_assert(index == nullptr || !index->indexed());
    // There is no CRC in plaintext G-Code.
    (void)ignore_crc;

    bool success = fseek(file.get(), offset, SEEK_SET) == 0;
    stream_mode_ = success ? StreamMode::gcode : StreamMode::none;
    return success ? Result_t::RESULT_OK : Result_t::RESULT_ERROR;
}
AbstractByteReader *PlainGcodeReader::stream_thumbnail_start(uint16_t expected_width, uint16_t expected_height, ImgType expected_type, bool allow_larger) {
    // search for begining of thumbnail in file
    static const size_t MAX_SEARCH_LINES = 2048;
    if (fseek(file.get(), 0, SEEK_SET) != 0) {
        stream_mode_ = StreamMode::none;
        return nullptr;
    }

    GcodeBuffer buffer;
    std::array<char, 82> candidate = {};
    size_t candidate_len = 0;
    bool candidate_active = false;
    unsigned int lines_searched = 0;
    while (lines_searched <= MAX_SEARCH_LINES) {
        if (stream_get_line_common(buffer, Continuations::Split) != Result_t::RESULT_OK) {
            break;
        }

        append_thumbnail_candidate(buffer.line, candidate, candidate_len, candidate_active, buffer.line_starts_physical_line);
        if (!buffer.line_complete) {
            continue;
        }
        ++lines_searched;

        const auto details = candidate_active
            ? thumbnail_details(std::string_view { candidate.data(), candidate_len })
            : std::nullopt;
        candidate_len = 0;
        candidate_active = false;
        if (!details.has_value()) {
            continue;
        }
        if (details->matches(expected_width, expected_height, expected_type, allow_larger)) {
            stream_mode_ = StreamMode::thumbnail;
            thumbnail_reader.gcode_reader = this;
            thumbnail_reader.thumbnail_size = details->num_bytes;
            thumbnail_reader.base64_decoder.reset();
            return &thumbnail_reader;
        } else {
            // Optimization: seek to the end of this thumbnail.
            //
            // This undershoots due to '; \n' but that's OK -  we end up in
            // the middle of base64-encoded data and look for prefix that is
            // not there, then continue with next full line.
            //
            // On malformed file it may overshoot too. Cry me a river.
            const long current_position = ftell(file.get());
            bool skip_ok = current_position >= 0;
            uint64_t target_value = 0;
            if (skip_ok) {
                const uint64_t current_value = static_cast<uint64_t>(current_position);
                skip_ok = current_value <= static_cast<uint64_t>(file_size);
                if (skip_ok) {
                    target_value = current_value + details->num_bytes;
                    const uint64_t range_end = target_value < file_size ? target_value + 1 : target_value;
                    skip_ok = target_value <= file_size
                        && target_value <= static_cast<uint64_t>(std::numeric_limits<long>::max())
                        && range_valid(static_cast<size_t>(current_value), static_cast<size_t>(range_end));
                }
            }

            if (skip_ok) {
                const long target = static_cast<long>(target_value);
                skip_ok = fseek(file.get(), target, SEEK_SET) == 0;
                bool line_start_known = target == 0;
                if (skip_ok && target > 0) {
                    skip_ok = fseek(file.get(), target - 1, SEEK_SET) == 0;
                    if (skip_ok) {
                        char previous = '\0';
                        const auto previous_result = stream_getc_impl(previous);
                        skip_ok = previous_result == Result_t::RESULT_OK
                            && fseek(file.get(), target, SEEK_SET) == 0;
                        if (skip_ok) {
                            line_start_known = previous == '\n' || previous == '\r';
                            if (!line_start_known) {
                                for (;;) {
                                    char c = '\0';
                                    const auto result = stream_getc_impl(c);
                                    if (result == Result_t::RESULT_OK) {
                                        if (c == '\n' || c == '\r') {
                                            line_start_known = true;
                                            break;
                                        }
                                    } else if (result == Result_t::RESULT_EOF) {
                                        line_start_known = true;
                                        break;
                                    } else {
                                        skip_ok = false;
                                        break;
                                    }
                                }
                            }
                        }
                    }
                }
                if (skip_ok) {
                    buffer.next_line_starts_physical_line = line_start_known;
                }
            }

            if (!skip_ok) {
                // Skipping is only an optimization. If the declared payload
                // is unavailable or the seek cannot be aligned, continue at
                // the first byte after the opener instead.
                if (current_position < 0 || fseek(file.get(), current_position, SEEK_SET) != 0) {
                    stream_mode_ = StreamMode::none;
                    return nullptr;
                }
                buffer.next_line_starts_physical_line = true;
            }
        }
    }

    stream_mode_ = StreamMode::none;
    return nullptr;
}

PlainGcodeReader::Result_t PlainGcodeReader::stream_getc_impl(char &out) {
    auto pos = ftell(file.get());
    if (!range_valid(pos, pos + 1)) {
        return Result_t::RESULT_OUT_OF_RANGE;
    }

    int iout = fgetc(file.get());
    if (iout == EOF) {
        return feof(file.get()) ? Result_t::RESULT_EOF : Result_t::RESULT_ERROR;
    }
    out = iout;
    return Result_t::RESULT_OK;
}
IGcodeReader::Result_t PlainGcodeReader::stream_get_line(GcodeBuffer &buffer, Continuations line_continations) {
    auto pos = ftell(file.get());
    if (!range_valid(pos, pos + 80)) {
        return Result_t::RESULT_OUT_OF_RANGE;
    }

    // Note: We assume, at least for now, that an incomplete line can happen
    // only in metadata, not in actual gcode.
    const bool previous_incomplete = !buffer.line_complete;
    bool whitespace_prefix = false;
    bool metadata_boundary = false;

    while (true) {
        // get raw line, then decide if to output it or not
        auto res = stream_get_line_common(buffer, line_continations);
        if (res != Result_t::RESULT_OK) {
            return res;
        }

        if (previous_incomplete) {
            // This is a continuation of previously incomplete line. That one is already analyzed.

            return Result_t::RESULT_OK;
        }

        // detect if line is metadata (it starts with ;)
        bool horizontal_whitespace = true;
        for (auto it = buffer.line.begin; it != buffer.line.end; ++it) {
            if (*it != ' ' && *it != '\t') {
                horizontal_whitespace = false;
                break;
            }
        }
        auto classification_line = buffer.line;
        classification_line.skip_ws();
        if (classification_line.is_empty()) {
            if (buffer.line_complete || !horizontal_whitespace) {
                whitespace_prefix = false;
            } else if (buffer.line_starts_physical_line) {
                whitespace_prefix = true;
            }
            continue;
        }
        buffer.line_has_only_whitespace_prefix = whitespace_prefix;
        whitespace_prefix = false;
        const bool is_metadata = (classification_line.front() == ';'); // metadata are encoded as comment, this will also pass actual comments that are not medatata, but there is no other way to differentiate between those
        const bool is_gcode = !is_metadata;

        bool output = true;
        if (stream_mode_ == StreamMode::metadata) {
            if (is_gcode) {
                metadata_boundary = true;
                ++gcodes_in_metadata;
            }

            // if we are reading metadata, read first x gcodes, that signals that metadata ends, and after that is done, seek to the end of file and continue streaming there
            // because that is where next interesting metadata is
            if (gcodes_in_metadata == stop_metadata_after_gcodes_num) {
                const long tail_start = static_cast<long>(file_size > search_last_x_bytes ? file_size - search_last_x_bytes : 0);
                const long current_position = ftell(file.get());
                if (current_position < 0) {
                    return Result_t::RESULT_ERROR;
                }

                if (tail_start > current_position) {
                    if (fseek(file.get(), tail_start, SEEK_SET) != 0) {
                        return Result_t::RESULT_ERROR;
                    }

                    bool line_start_known = true;
                    if (tail_start > 0) {
                        if (fseek(file.get(), tail_start - 1, SEEK_SET) != 0) {
                            return Result_t::RESULT_ERROR;
                        }
                        char previous = '\0';
                        const auto previous_result = stream_getc_impl(previous);
                        if (fseek(file.get(), tail_start, SEEK_SET) != 0) {
                            return Result_t::RESULT_ERROR;
                        }

                        if (previous_result == Result_t::RESULT_OK) {
                            if (previous != '\n' && previous != '\r') {
                                for (;;) {
                                    char c = '\0';
                                    const auto result = stream_getc_impl(c);
                                    if (result == Result_t::RESULT_OK) {
                                        if (c == '\n' || c == '\r') {
                                            break;
                                        }
                                    } else if (result == Result_t::RESULT_EOF) {
                                        break;
                                    } else {
                                        return result;
                                    }
                                }
                            }
                        } else {
                            // The predecessor may be outside the downloaded
                            // range. Do not guess that the tail is a new line.
                            line_start_known = false;
                        }
                    }

                    // The seek above starts a fresh physical line only when
                    // its predecessor was checked successfully.
                    buffer.next_line_starts_physical_line = line_start_known;
                }
                ++gcodes_in_metadata; // to not seek again next time
            }
            output = is_metadata;

        } else if (stream_mode_ == StreamMode::gcode) {
            // if reading gcodes, return everything including metadata, that makes it possible for resume at specified position
            output = true;
        } else {
            return Result_t::RESULT_ERROR;
        }
        if (output) {
            buffer.metadata_boundary_before_line = metadata_boundary;
            return Result_t::RESULT_OK;
        }
    }
    return Result_t::RESULT_EOF;
}

WritableBytes PlainGcodeReader::ThumbnailReader::read(WritableBytes buffer) {
    // TODO implement reading multiple bytes at a time
    size_t n = buffer.size();
    size_t pos = 0;
    auto data = buffer.data();
    while (n != pos) {
        char c;
        if (getc(c) == IGcodeReader::Result_t::RESULT_OK) {
            data[pos++] = (std::byte)c;
        } else {
            break;
        }
    }
    return { data, pos };
}

IGcodeReader::Result_t PlainGcodeReader::ThumbnailReader::getc(char &out) {
    FILE *file = gcode_reader->file.get();
    long pos = ftell(file);
    while (true) {
        if (thumbnail_size == 0) {
            return Result_t::RESULT_EOF;
        }
        if (!gcode_reader->range_valid(pos, pos + 1)) {
            return Result_t::RESULT_OUT_OF_RANGE;
        }
        int c = fgetc(file);
        if (feof(file)) {
            return Result_t::RESULT_EOF;
        }
        if (ferror(file) && errno == EAGAIN) {
            return Result_t::RESULT_ERROR;
        }
        pos++;

        // skip non-base64 characters
        if (c == '\r' || c == '\n' || c == ' ' || c == ';') {
            continue;
        }
        --thumbnail_size;

        using Result = base64::Base64Decoder::DecodeResult;
        switch (base64_decoder.decode(c, reinterpret_cast<std::byte &>(out))) {

        case Result::error:
            return Result_t::RESULT_ERROR;

        case Result::new_output:
            return Result_t::RESULT_OK;

        case Result::no_output:
            // Continue loop
            break;
        }
    }
}

uint32_t PlainGcodeReader::get_gcode_stream_size_estimate() {
    return file_size;
}

uint32_t PlainGcodeReader::get_gcode_stream_size() {
    return file_size;
}

std::optional<IGcodeReader::ThumbnailDetails> PlainGcodeReader::thumbnail_details(GcodeBuffer::String comment) {
    return thumbnail_details(std::string_view { comment.begin, comment.len() });
}

std::optional<IGcodeReader::ThumbnailDetails> PlainGcodeReader::thumbnail_details(std::string_view comment) {
    constexpr std::string_view thumbnail_begin_png = "; thumbnail begin ";
    constexpr std::string_view thumbnail_begin_qoi = "; thumbnail_QOI begin ";
    ThumbnailDetails result;
    if (comment.starts_with(thumbnail_begin_png)) {
        result.type = ImgType::PNG;
        comment.remove_prefix(thumbnail_begin_png.size());
    } else if (comment.starts_with(thumbnail_begin_qoi)) {
        result.type = ImgType::QOI;
        comment.remove_prefix(thumbnail_begin_qoi.size());
    } else {
        return std::nullopt;
    }

    while (!comment.empty() && (comment.front() == ' ' || comment.front() == '\t')) {
        comment.remove_prefix(1);
    }
    const char *it = comment.data();
    const char *end = comment.data() + comment.size();
    const auto parse_unsigned = [&](unsigned long long maximum, unsigned long long &value) {
        if (it == end || *it < '0' || *it > '9') {
            return false;
        }

        value = 0;
        do {
            const unsigned digit = static_cast<unsigned>(*it - '0');
            if (value > (maximum - digit) / 10) {
                return false;
            }
            value = value * 10 + digit;
            ++it;
        } while (it != end && *it >= '0' && *it <= '9');
        return true;
    };

    unsigned long long width = 0;
    unsigned long long height = 0;
    unsigned long long num_bytes = 0;
    if (!parse_unsigned(std::numeric_limits<uint16_t>::max(), width)
        || it == end || *it++ != 'x'
        || !parse_unsigned(std::numeric_limits<uint16_t>::max(), height)
        || it == end || (*it != ' ' && *it != '\t')) {
        return std::nullopt;
    }

    do {
        ++it;
    } while (it != end && (*it == ' ' || *it == '\t'));

    if (!parse_unsigned(std::numeric_limits<uint32_t>::max(), num_bytes)) {
        return std::nullopt;
    }
    while (it != end && (*it == ' ' || *it == '\t')) {
        ++it;
    }
    if (it != end) {
        return std::nullopt;
    }

    result.width = static_cast<uint16_t>(width);
    result.height = static_cast<uint16_t>(height);
    result.num_bytes = static_cast<unsigned long>(num_bytes);
    return result;
}

bool PlainGcodeReader::valid_for_print([[maybe_unused]] bool full_check) {
    // if entire file valid (for short files), or head and tail valid (for long files)
    uint32_t tail_start = (file_size > search_last_x_bytes) ? (file_size - search_last_x_bytes) : 0;
    return range_valid(0, file_size) || (range_valid(0, header_metadata_size) && range_valid(tail_start, file_size));
}
