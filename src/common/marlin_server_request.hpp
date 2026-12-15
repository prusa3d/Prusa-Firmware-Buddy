#pragma once

#include <encoded_fsm_response.hpp>
#include <freertos/queue.hpp>
#include <marlin_events.h>
#include <gcode/inject_queue_actions.hpp>
#include <warning_type.hpp>
#include <option/has_selftest.h>
#include <option/has_cancel_object.h>
#include <selftest/selftest_data.hpp>
#include <buddy/filename_defs.hpp>

namespace marlin_server {

/// marlin_client -> marlin_server request
struct Request {
    enum class Type : uint8_t {
        Gcode,
        Inject,
        GcodeInterrupt,
        SetVariable,
        Babystep,
#if HAS_SELFTEST()
        TestStart,
#endif
        PrintStart,
        CancelObjectID,
        UncancelObjectID,
        SetWarning,
    };

    union {
        int cancel_object_id = 0; // Type::CancelObjectID/Type::UncancelObjectID
        struct {
            uintptr_t variable;
            union {
                float float_value;
                uint32_t uint32_value;
            };
        } set_variable; // Type::SetVariable
        struct {
            uint64_t test_mask;
            selftest::TestData test_data;
        } test_start; // Type::TestStart
        char gcode[MARLIN_MAX_REQUEST]; // Type::Gcode
        InjectQueueRecord inject; // Type::Inject
        GCodeLiteral gcode_interrupt; // Type::GcodeInterrupt
        float babystep; // Type::Babystep
        struct {
            // Short-name directories plus the selected long file name.
            // Clipping that name can open a different file.
            char filename[filename_defs::hybrid_path_buffer_size];
            static_assert(std::to_underlying(PreviewSkipIfAble::_count) <= (1 << 2));
            PreviewSkipIfAble skip_preview : 2;
            ResetToolMapping reset_tool_mapping : 1;
        } print_start; // Type::PrintStart
        WarningType warning_type;
    };

    /// if it is set to 1, then the marlin server sends an acknowledge (default)
    /// in some cases (sending a request from svc task) waiting is prohibited and it is necessary not to request an acknowledgment
    unsigned response_required : 1;
    unsigned client_id : 7;
    Type type;
};

using RequestQueue = freertos::Queue<Request, 1>;
extern RequestQueue request_queue;

enum class RequestFlag : uint8_t {
    PrintAbort,
    PrintPause,
    PrintResume,
    TryRecoverFromMediaError,
    PrintExit,
    KnobMoveUp,
    KnobMoveDown,
    KnobClick,
#if HAS_SELFTEST()
    TestAbort,
#endif
#if HAS_CANCEL_OBJECT()
    CancelCurrentObject,
#endif
    _cnt
};

} // namespace marlin_server
