/// @file
#if WASM
using uint8_t = unsigned char;
using uint16_t = unsigned short;
// Freestanding equivalents of the fixed-size container and iterator helpers;
// the production control flow below is inserted without modification.
namespace std {
template <typename T, unsigned N>
struct array {
    T values[N];
    using const_iterator = const T *;
    T *begin() { return values; }
    T *end() { return values + N; }
    const T *begin() const { return values; }
    const T *end() const { return values + N; }
    T &operator[](unsigned i) { return values[i]; }
    const T &operator[](unsigned i) const { return values[i]; }
    bool operator==(const array &other) const {
        for (unsigned i = 0; i < N; ++i) {
            if (values[i] != other.values[i]) {
                return false;
            }
        }
        return true;
    }
};
template <typename T, typename... U>
array(T, U...) -> array<T, 1 + sizeof...(U)>;
template <typename T>
T next(T pointer) { return pointer + 1; }
template <typename T>
uint8_t to_underlying(T value) { return static_cast<uint8_t>(value); }
} // namespace std
#else
    #include <array>
    #include <cstdint>
    #include <iterator>
    #include <utility>
    #include <iostream>
    #include <stdexcept>
    #include <string>
    #include <vector>
#endif

#define log_info(...)    ((void)0)
#define log_warning(...) ((void)0)

namespace buddy {
enum class BootstrapStage { looking_for_puppies };
void bootstrap_state_set(int, BootstrapStage) {}
namespace puppies {
    using buddy::BootstrapStage;
    enum class Dock : uint8_t { MODULAR_BED,
        DWARF_1,
        DWARF_2,
        OPTIONAL };
    enum class PuppyType : uint8_t { MODULARBED = 43,
        DWARF = 42 };
    constexpr std::array DOCKS { Dock::MODULAR_BED, Dock::DWARF_1, Dock::DWARF_2, Dock::OPTIONAL };
    using DockIterator = decltype(DOCKS)::const_iterator;
    struct Board {
        bool present;
        PuppyType type;
        unsigned address = 0;
        unsigned drops_left = 0;
        unsigned drops_after_reset = 0;
    };
    std::array<Board, 4> boards;
    std::array<unsigned, 4> assignments, resets, scans;
    unsigned verify_calls, read_queries;
    bool force_contested, force_verify_failure;
#if !WASM
    std::vector<std::string> events;
    #define record_event(event) events.push_back(event)
#else
    #define record_event(event) ((void)0)
    bool current_ok = true;
#endif
    void osDelay(unsigned value) { record_event("delay:" + std::to_string(value)); }
    PuppyType to_puppy_type(Dock dock) { return dock == Dock::MODULAR_BED ? PuppyType::MODULARBED : PuppyType::DWARF; }
    struct Info {
        const char *name;
    };
    Info get_puppy_info(PuppyType type) { return { type == PuppyType::MODULARBED ? "bed" : "dwarf" }; }
    bool is_dynamicly_addressable(PuppyType) { return true; }

    struct BootloaderProtocol {
        enum Address : uint8_t { DEFAULT_ADDRESS = 0,
            FIRST_ASSIGNED = 10 };
        enum status_t { COMMAND_OK,
            NO_RESPONSE };
        Address target = DEFAULT_ADDRESS;
        void set_address(Address value) { target = value; }
        status_t get_protocolversion(uint16_t &version) {
            ++read_queries;
            if (force_verify_failure) {
                version = 0x0302;
                return COMMAND_OK;
            }
            for (const auto &board : boards) {
                if (board.present && board.address == target) {
                    version = 0x0302;
                    return COMMAND_OK;
                }
            }
            return NO_RESPONSE;
        }
    };

    class PuppyBootstrap {
    public:
        struct BootstrapResult {
            uint16_t docks_preset = 0;
            void set_dock_occupied(Dock dock) { docks_preset |= 1u << unsigned(dock); }
            bool is_dock_occupied(Dock dock) const { return docks_preset & (1u << unsigned(dock)); }
        };
        enum class DiscoverResult { found,
            silent,
            contested };
        struct AddressAssignmentResult {
            BootstrapResult config;
            bool contested = false;
        };
        static BootloaderProtocol::Address get_boot_address_for_dock(Dock dock) { return BootloaderProtocol::Address(10 + unsigned(dock)); }
#if FIXED
        AddressAssignmentResult run_address_assignment(BootstrapResult minimal_config);
        AddressAssignmentResult run(BootstrapResult config) { return run_address_assignment(config); }
#else
        AddressAssignmentResult run_address_assignment();
        AddressAssignmentResult run(BootstrapResult) { return run_address_assignment(); }
#endif
        bool verify_address_assignment(BootstrapResult result);
        void assign_address(BootloaderProtocol::Address old_address, BootloaderProtocol::Address new_address) {
            ++assignments[unsigned(new_address) - 10];
            record_event("assign:" + std::to_string(new_address));
            for (auto &board : boards) {
                if (board.present && board.address == old_address) {
                    if (board.drops_left) {
                        --board.drops_left;
                    } else {
                        board.address = new_address;
                    }
                }
            }
        }
        void reset_puppies_range(DockIterator begin, DockIterator end) {
            for (auto it = begin; it != end; ++it) {
                const auto idx = unsigned(*it);
                ++resets[idx];
                record_event("reset:" + std::to_string(idx));
                boards[idx].address = 0;
                boards[idx].drops_left = boards[idx].drops_after_reset;
            }
        }
        DiscoverResult discover(PuppyType expected, BootloaderProtocol::Address address) {
            ++scans[unsigned(address) - 10];
            if (force_contested) {
                return DiscoverResult::contested;
            }
            unsigned replies = 0;
            PuppyType actual {};
            for (const auto &board : boards) {
                if (board.present && board.address == address) {
                    ++replies;
                    actual = board.type;
                }
            }
            if (!replies) {
                return DiscoverResult::silent;
            }
            return replies == 1 && actual == expected ? DiscoverResult::found : DiscoverResult::contested;
        }
        BootloaderProtocol flasher;
    };

    // PRODUCTION_METHODS: the runner inserts the two verbatim production methods here.

    void setup(unsigned bed_drops = 0) {
        boards = { { { true, PuppyType::MODULARBED, 0, bed_drops, bed_drops },
            { true, PuppyType::DWARF }, { true, PuppyType::DWARF }, { false, PuppyType::DWARF } } };
        assignments = {};
        resets = {};
        scans = {};
        verify_calls = read_queries = 0;
        force_contested = force_verify_failure = false;
#if !WASM
        events.clear();
#endif
    }
    PuppyBootstrap::BootstrapResult required() { return { 0b111 }; }
    void require(bool ok, const char *message) {
#if WASM
        current_ok &= ok;
#else
        if (!ok) {
            throw std::runtime_error(message);
        }
#endif
    }
    bool complete(PuppyBootstrap::AddressAssignmentResult result) { return !result.contested && (result.config.docks_preset & 0b111) == 0b111; }

    int suite() {
        unsigned failed = 0, passed = 0;
#if WASM
        unsigned test_index = 0;
        auto test = [&](const char *, auto execute) {
            current_ok = true;
            execute();
            if (current_ok) {
                ++passed;
            } else {
                failed |= 1u << test_index;
            }
            ++test_index;
        };
#else
        auto test = [&](const char *name, auto execute) {
            try {
                execute();
                ++passed;
                std::cout << "PASS " << name << '\n';
            } catch (const std::exception &error) {
                ++failed;
                std::cout << "FAIL " << name << ": " << error.what() << '\n';
            }
        };
#endif
        test("normal discovery and optional empty slot", [] {
            setup();
            PuppyBootstrap bootstrap;
            require(complete(bootstrap.run(required())), "normal startup failed");
            require(assignments == std::array<unsigned, 4> { 1, 1, 1, 1 }, "optional empty slot retried");
            require(resets[0] == 0 && read_queries == 1, "extra bed reset or pre-assignment read query");
        });
        constexpr std::array dropped_assignments { 1u, 2u };
        for (unsigned drops : dropped_assignments) {
            test(drops == 1 ? "first unacknowledged bed assignment lost" : "two bed assignments lost", [drops] {
                setup(drops);
                PuppyBootstrap bootstrap;
                require(complete(bootstrap.run(required())), "present required bed not recovered");
                require(assignments[0] == drops + 1, "wrong bed retry count");
                require(boards[0].address == 10 && boards[1].address == 11 && boards[2].address == 12, "wrong final addresses");
                require(resets[0] == 0 && read_queries == 1, "recovery added a bed reset or diagnostic query");
            });
        }
        test("first Dwarf assignment lost", [] {
            setup();
            boards[1].drops_after_reset = 1;
            PuppyBootstrap bootstrap;
            require(complete(bootstrap.run(required())), "required Dwarf not recovered");
            require(assignments[1] == 2, "Dwarf retry count");
        });
        test("missing required bed is bounded and blocks later assignments", [] {
            setup();
            boards[0].present = false;
            PuppyBootstrap bootstrap;
            const auto result = bootstrap.run(required());
            require(!complete(result), "missing bed falsely accepted");
            require(assignments[0] == 3 && scans[0] == 3, "required bed retry limit");
            require(assignments[1] == 0 && read_queries == 0, "advanced past missing required bed");
        });
        test("persistently silent required bed cannot adopt the next address", [] {
            setup(100);
            PuppyBootstrap bootstrap;
            require(!complete(bootstrap.run(required())), "persistent loss accepted");
            require(assignments[0] == 3 && assignments[1] == 0, "advanced to next address");
            require(boards[0].address == 0 && resets[0] == 0, "required bed addressed as another dock");
        });
        test("permanent contested discovery remains fatal to sweep", [] {
            setup();
            force_contested = true;
            PuppyBootstrap bootstrap;
            const auto result = bootstrap.run(required());
            require(result.contested && !complete(result), "contested reply accepted");
            require(assignments[0] == 3 && assignments[1] == 0, "contested retry limit");
        });
        test("missing required Dwarf preserves previously found bed", [] {
            setup();
            boards[1].present = false;
            PuppyBootstrap bootstrap;
            const auto result = bootstrap.run(required());
            require(!complete(result) && result.config.is_dock_occupied(Dock::MODULAR_BED), "partial config lost or accepted");
            require(assignments[0] == 1 && assignments[1] == 3 && assignments[2] == 0, "required Dwarf exhaustion not bounded");
        });
        test("wrong type is never accepted as required bed", [] {
            setup();
            boards[0].type = PuppyType::DWARF;
            PuppyBootstrap bootstrap;
            const auto result = bootstrap.run(required());
            require(result.contested && !complete(result), "wrong HW type accepted");
        });
        test("final address verification remains mandatory", [] {
            setup();
            force_verify_failure = true;
            PuppyBootstrap bootstrap;
            require(bootstrap.run(required()).contested, "unassigned responder accepted by final verification");
        });
        test("outer resets repeat the lost-first-frame problem in baseline", [] {
            setup(1);
            PuppyBootstrap bootstrap;
            bool ready = false;
            for (unsigned round = 0; round < 3; ++round) {
                bootstrap.reset_puppies_range(DOCKS.begin(), DOCKS.end());
                if (complete(bootstrap.run(required()))) {
                    ready = true;
                    break;
                }
            }
            require(ready, "all three whole-bootstrap rounds fail");
        });
#if WASM
        return failed;
#else
        std::cout << "RESULT passed=" << passed << " failed=" << failed << '\n';
        return failed ? 1 : 0;
#endif
    }
} // namespace puppies
} // namespace buddy
#if WASM
extern "C" unsigned run_tests() { return buddy::puppies::suite(); }
#else
int main() { return buddy::puppies::suite(); }
#endif
