#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/generators/catch_generators_range.hpp>
#include "dummy_eeprom_chip.h"
#include <crc32.hpp>
#include <journal/backend.hpp>
#include <journal/store.hpp>

static constexpr const char *key = "data";
static constexpr size_t header_size = 6;

inline constexpr int32_t default_int32_t { 0 };

constexpr size_t chip_journal_start_address = 100;
constexpr size_t chip_journal_size = 8096 - chip_journal_start_address;

using namespace journal;

inline journal::Backend &Test_EEPROM_journal() {
    return journal::backend_instance<chip_journal_start_address, chip_journal_size, get_eeprom_chip>();
}
void reinit_journal() {
    new (&Test_EEPROM_journal()) Backend(chip_journal_start_address, chip_journal_size, get_eeprom_chip());
}
CATCH_REGISTER_ENUM(Backend::BankState, Backend::BankState::Valid, Backend::BankState::MissingEndItem, Backend::BankState::Corrupted);

void append(std::vector<std::byte> &buffer, const auto &obj) {
    const auto obj_bytes = trivial_as_bytes(obj);
    buffer.insert(buffer.end(), obj_bytes.begin(), obj_bytes.end());
}

std::vector<std::byte> create_transaction(size_t num_of_items, uint16_t start_id = 0) {
    std::vector<std::byte> transaction {};
    if (num_of_items == 0) {
        return transaction;
    }
    for (size_t i = 0; i < num_of_items; i++) {
        const bool last_item = i + 1 == num_of_items;
        constexpr uint16_t data_len = 10;
        append(transaction, Backend::ItemHeader { last_item, static_cast<unsigned int>(start_id + i), data_len });
        std::array<std::byte, data_len> data;
        data.fill(std::byte { 0xAB });
        append(transaction, data);
    }
    append(transaction, crc32(0, transaction));
    return transaction;
}

std::vector<std::byte> create_last_item() {
    std::vector<std::byte> last_item {};
    append(last_item, Backend::LAST_ITEM_STOP);
    append(last_item, crc32(0, last_item));
    return last_item;
}

TEST_CASE("journal::EEPROM::Test transaction validation") {
    DummyEepromChip storage;
    const uint16_t next_free = storage.set(0, create_transaction(3));
    Backend journal(0, 1024, storage);

    SECTION("Correct data") {
        auto pos_read = journal.get_next_transaction(0, 1024);
        REQUIRE(pos_read.has_value());
        auto [address, read_pos, num_of_items_loc] = pos_read.value();
        REQUIRE(read_pos == next_free);
        REQUIRE(num_of_items_loc == 3);
    }
    SECTION("Short buffer") {
        auto pos_read = journal.get_next_transaction(0, next_free - 10);
        REQUIRE_FALSE(pos_read.has_value());
    }
    SECTION("Corrupetd data") {
        storage.set(4, std::byte { 0xcf });
        storage.set(5, std::byte { 0xcf });
        auto pos_read = journal.get_next_transaction(0, 1024);
        REQUIRE_FALSE(pos_read.has_value());
    }
    SECTION("Missing last item") {
        Backend::ItemHeader header { false, 1, 10 };
        storage.set(next_free - 4 - 10 - 3, trivial_as_bytes(header));
        auto pos_read = journal.get_next_transaction(0, 1024);
        REQUIRE_FALSE(pos_read.has_value());
    }
}

TEST_CASE("journal::EEPROM::Test multiple transactions validation") {
    DummyEepromChip storage;
    Backend journal(0, 1024, storage);

    SECTION("Just valid header") {
        auto res = journal.validate_transactions(0);
        auto [state, num_of_transactions, last_transaction] = res;
        REQUIRE(state == Backend::BankState::Corrupted);
        REQUIRE(last_transaction == 0);
        REQUIRE(num_of_transactions == 0);
    }

    SECTION("Empty bank") {
        storage.set(0, create_last_item());
        auto res = journal.validate_transactions(0);
        auto [state, num_of_transactions, last_transaction] = res;
        REQUIRE(state == Backend::BankState::Valid);
        REQUIRE(last_transaction == 0);
        REQUIRE(num_of_transactions == 0);
    }

    SECTION("Transaction without end item") {
        const uint16_t next_free = storage.set(0, create_transaction(3));
        auto res = journal.validate_transactions(0);
        auto [state, num_of_transactions, last_transaction] = res;
        REQUIRE(state == Backend::BankState::MissingEndItem);
        REQUIRE(last_transaction == next_free);
        REQUIRE(num_of_transactions == 1);
    }

    SECTION("Transaction with end item") {
        const uint16_t next_free = storage.set(0, create_transaction(3));
        storage.set(next_free, create_last_item());

        auto res = journal.validate_transactions(0);
        auto [state, num_of_transactions, last_transaction] = res;
        REQUIRE(state == Backend::BankState::Valid);
        REQUIRE(last_transaction == next_free);
        REQUIRE(num_of_transactions == 1);
    }

    SECTION("Multiple transactions") {
        uint16_t next_free = 0;
        next_free = storage.set(next_free, create_transaction(3));
        next_free = storage.set(next_free, create_transaction(5));
        next_free = storage.set(next_free, create_transaction(8));
        storage.set(next_free, create_last_item());

        auto res = journal.validate_transactions(0);
        auto [state, num_of_transactions, last_transaction] = res;
        REQUIRE(state == Backend::BankState::Valid);
        REQUIRE(last_transaction == next_free);
        REQUIRE(num_of_transactions == 3);
    }

    SECTION("Multiple transactions without ending item") {
        uint16_t next_free = 0;
        next_free = storage.set(next_free, create_transaction(3));
        next_free = storage.set(next_free, create_transaction(5));
        next_free = storage.set(next_free, create_transaction(8));

        auto res = journal.validate_transactions(0);
        auto [state, num_of_transactions, last_transaction] = res;
        REQUIRE(state == Backend::BankState::MissingEndItem);
        REQUIRE(last_transaction == next_free);
        REQUIRE(num_of_transactions == 3);
    }
}

TEST_CASE("journal::EEPROM::Test item loading") {
    DummyEepromChip storage;
    Backend journal(0, 1024, storage);

    size_t num_of_items = 0;

    const auto load_fnc = [&num_of_items](uint16_t id, Bytes buffer) {
        REQUIRE(id == num_of_items);
        num_of_items++;
        REQUIRE(buffer.size() == 10);
    };

    SECTION("Single transaction") {
        const uint16_t next_free = storage.set(0, create_transaction(3));
        journal.load_items(0, next_free, load_fnc);
        REQUIRE(num_of_items == 3);
    }
    SECTION("Multiple transactions") {
        uint16_t next_free = 0;
        next_free = storage.set(next_free, create_transaction(3));
        next_free = storage.set(next_free, create_transaction(3, 3));
        journal.load_items(0, next_free, load_fnc);
        REQUIRE(num_of_items == 6);
    }
}

TEST_CASE("journal::EEPROM::Test Bank choosing") {
    eeprom_chip.clear();
    Backend config_store(0, 8096, get_eeprom_chip());

    SECTION("Cold start") {
        auto res = config_store.choose_bank();
        REQUIRE_FALSE(res.has_value());
    }
    SECTION("Bank 1 valid") {
        Backend::BankHeader header { .sequence_id = 0, .version = Backend::CURRENT_VERSION };
        config_store.init_bank(Backend::BankSelector::First, header.sequence_id);
        auto res = config_store.choose_bank();
        REQUIRE(res.has_value());
        REQUIRE(res->main_bank == header);
        REQUIRE(res->main_bank_selector == Backend::BankSelector::First);
        REQUIRE_FALSE(res->secondary_bank.has_value());
        REQUIRE_FALSE(res->secondary_bank_selector.has_value());
    }
    SECTION("Bank 2 valid") {
        Backend::BankHeader header { .sequence_id = 0, .version = Backend::CURRENT_VERSION };
        config_store.init_bank(Backend::BankSelector::Second, header.sequence_id);
        auto res = config_store.choose_bank();
        REQUIRE(res.has_value());
        REQUIRE(res->main_bank == header);
        REQUIRE(res->main_bank_selector == Backend::BankSelector::Second);
        REQUIRE_FALSE(res->secondary_bank.has_value());
        REQUIRE_FALSE(res->secondary_bank_selector.has_value());
    }
    SECTION("Both valid, bank 1 newer") {
        Backend::BankHeader primary_header { .sequence_id = 1, .version = Backend::CURRENT_VERSION };
        config_store.init_bank(Backend::BankSelector::First, primary_header.sequence_id);
        Backend::BankHeader secondary_header { .sequence_id = 0, .version = Backend::CURRENT_VERSION };
        config_store.init_bank(Backend::BankSelector::Second, secondary_header.sequence_id);
        auto res = config_store.choose_bank();
        REQUIRE(res.has_value());
        REQUIRE(res->main_bank.sequence_id == primary_header.sequence_id);
        REQUIRE(res->main_bank_selector == Backend::BankSelector::First);
        REQUIRE(res->secondary_bank.has_value());
        REQUIRE(res->secondary_bank_selector.has_value());
        REQUIRE(res->secondary_bank->sequence_id == secondary_header.sequence_id);
        REQUIRE(res->secondary_bank_selector == Backend::BankSelector::Second);
    }
    SECTION("Both valid, bank 2 newer") {
        Backend::BankHeader primary_header { .sequence_id = 1, .version = Backend::CURRENT_VERSION };
        config_store.init_bank(Backend::BankSelector::Second, primary_header.sequence_id);
        Backend::BankHeader secondary_header { .sequence_id = 0, .version = Backend::CURRENT_VERSION };
        config_store.init_bank(Backend::BankSelector::First, secondary_header.sequence_id);
        auto res = config_store.choose_bank();
        REQUIRE(res.has_value());
        REQUIRE(res->main_bank.sequence_id == primary_header.sequence_id);
        REQUIRE(res->main_bank_selector == Backend::BankSelector::Second);
        REQUIRE(res->secondary_bank.has_value());
        REQUIRE(res->secondary_bank_selector.has_value());
        REQUIRE(res->secondary_bank->sequence_id == secondary_header.sequence_id);
        REQUIRE(res->secondary_bank_selector == Backend::BankSelector::First);
    }
    SECTION("Both valid, edge id values") {
        Backend::BankHeader primary_header { .sequence_id = std::numeric_limits<uint32_t>::min(), .version = Backend::CURRENT_VERSION };
        config_store.init_bank(Backend::BankSelector::Second, primary_header.sequence_id);
        Backend::BankHeader secondary_header { .sequence_id = std::numeric_limits<uint32_t>::max(), .version = Backend::CURRENT_VERSION };
        config_store.init_bank(Backend::BankSelector::First, secondary_header.sequence_id);
        auto res = config_store.choose_bank();
        REQUIRE(res.has_value());
        REQUIRE(res->main_bank.sequence_id == primary_header.sequence_id);
        REQUIRE(res->main_bank_selector == Backend::BankSelector::Second);
        REQUIRE(res->secondary_bank.has_value());
        REQUIRE(res->secondary_bank_selector.has_value());
        REQUIRE(res->secondary_bank->sequence_id == secondary_header.sequence_id);
        REQUIRE(res->secondary_bank_selector == Backend::BankSelector::First);
    }
}

struct TestStruct {
    int32_t int32 = 0;
    std::array<uint8_t, 10> data = {};
    bool operator==(const TestStruct &rhs) const {
        return int32 == rhs.int32 && data == rhs.data;
    }
    bool operator!=(const TestStruct &rhs) const {
        return !(rhs == *this);
    }
};
struct NestedStruct {
    bool operator==(const NestedStruct &rhs) const {
        return test_struct == rhs.test_struct && is_valid == rhs.is_valid;
    }
    bool operator!=(const NestedStruct &rhs) const {
        return !(rhs == *this);
    }
    TestStruct test_struct;
    bool is_valid = false;
};

uint32_t calculate_crc(uint32_t crc, uint16_t id, bool last_item, std::span<const uint8_t> data) {
    Backend::ItemHeader header { .last_item = last_item, .id = id, .len = static_cast<uint16_t>(data.size()) };
    return Backend::calculate_crc(header, std::as_bytes(data), crc);
}

TEST_CASE("journal::EEPROM::Test transaction creation") {
    DummyEepromChip storage;
    static constexpr uint16_t bank_size = 8096 / 2;
    Backend journal(0, bank_size, storage);
    std::array<uint8_t, 10> data { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10 };

    journal.init_bank(Backend::BankSelector::First, 1);
    journal.current_address = Backend::BANK_HEADER_SIZE_WITH_CRC;

    SECTION("Single item transaction") {
        journal.store_single_item(1, std::as_bytes(std::span { data }));

        auto const [state, num_of_transactions, end_of_last_transaction] = journal.validate_transactions(Backend::BANK_HEADER_SIZE_WITH_CRC);
        REQUIRE(state == Backend::BankState::Valid);
        REQUIRE(num_of_transactions == 1);
    }

    SECTION("Multiple item transaction") {
        REQUIRE_FALSE(journal.transaction.has_value());
        journal.transaction_start();
        REQUIRE(journal.transaction.has_value());

        uint32_t crc = 0;
        size_t item_count = 4;
        uint16_t last_item_address = journal.current_address;

        for (size_t i = 0; i < item_count; i++) {

            journal.save(1, std::as_bytes(std::span { data }));

            REQUIRE(last_item_address == journal.transaction->last_item_address);
            last_item_address = journal.current_address;

            uint32_t last_item_crc = calculate_crc(crc, 1, true, data);
            crc = calculate_crc(crc, 1, false, data);
            INFO("Current item loop number is " << i + 1);
            REQUIRE(crc == journal.transaction->crc);
            REQUIRE(last_item_crc == journal.transaction->last_item_crc);
            REQUIRE(journal.transaction->item_count == i + 1);
        }

        REQUIRE(journal.transaction.has_value());
        journal.transaction_end();
        REQUIRE_FALSE(journal.transaction.has_value());

        auto const [state, num_of_transactions, end_of_last_transaction] = journal.validate_transactions(Backend::BANK_HEADER_SIZE_WITH_CRC);
        REQUIRE(state == Backend::BankState::Valid);
        REQUIRE(num_of_transactions == 1);
    }
}

inline constexpr TestStruct default_test_struct {};
inline constexpr NestedStruct default_nested_struct {};

struct TestEEPROMJournalConfigV0 : public CurrentStoreConfig<Backend, Test_EEPROM_journal> {
    StoreItem<int32_t, default_int32_t, ItemFlags {}, 0xAA> int_item;
    StoreItem<TestStruct, default_test_struct, ItemFlags {}, 0x1000> struct_item;
    StoreItem<NestedStruct, default_nested_struct, ItemFlags {}, 0x2000> nested_struct_item;
};
struct TestDeprecatedEEPROMJournalItemsV0 : public DeprecatedStoreConfig<Backend> {
};

static_assert(journal::has_unique_items<TestEEPROMJournalConfigV0>(), "Just added items are causing collisions");

inline constexpr std::array<journal::Backend::MigrationFunction, 0> test_migration_functions_v0 {};
inline constexpr std::span<const journal::Backend::MigrationFunction> test_migration_functions_span_v0 { test_migration_functions_v0 };

TEST_CASE("journal::EEPROM::Config Store") {
    eeprom_chip.clear();
    reinit_journal();
    auto local_store = std::make_unique<Store<TestEEPROMJournalConfigV0, TestDeprecatedEEPROMJournalItemsV0, test_migration_functions_span_v0>>();
    local_store->init();
    local_store->load_all();
    REQUIRE(Test_EEPROM_journal().journal_state == Backend::JournalState::ColdStart);
    REQUIRE(Test_EEPROM_journal().current_bank == Backend::BankSelector::First);
    REQUIRE(Test_EEPROM_journal().current_address == Test_EEPROM_journal().start_address + 10);

    SECTION("Basic ops") {
        local_store->int_item.set(10);

        reinit_journal();
        local_store = std::make_unique<Store<TestEEPROMJournalConfigV0, TestDeprecatedEEPROMJournalItemsV0, test_migration_functions_span_v0>>();

        local_store->init();
        local_store->load_all();
        REQUIRE(Test_EEPROM_journal().current_bank == Backend::BankSelector::First);
        REQUIRE(Test_EEPROM_journal().current_address == Test_EEPROM_journal().start_address + 21);
        REQUIRE(Test_EEPROM_journal().journal_state == Backend::JournalState::ValidStart);
        REQUIRE(local_store->int_item.get() == 10);
        local_store->int_item.set(12);
        REQUIRE(Test_EEPROM_journal().current_address == Test_EEPROM_journal().start_address + 32);

        reinit_journal();
        local_store = std::make_unique<Store<TestEEPROMJournalConfigV0, TestDeprecatedEEPROMJournalItemsV0, test_migration_functions_span_v0>>();

        local_store->init();
        local_store->load_all();
        REQUIRE(Test_EEPROM_journal().current_bank == Backend::BankSelector::Second);
        REQUIRE(Test_EEPROM_journal().current_address == Test_EEPROM_journal().start_address + Test_EEPROM_journal().bank_size + 21);
        REQUIRE(Test_EEPROM_journal().journal_state == Backend::JournalState::ValidStart);
        REQUIRE(local_store->int_item.get() == 12);
        local_store->int_item.set(13);

        reinit_journal();
        local_store = std::make_unique<Store<TestEEPROMJournalConfigV0, TestDeprecatedEEPROMJournalItemsV0, test_migration_functions_span_v0>>();

        local_store->init();
        local_store->load_all();
        REQUIRE(Test_EEPROM_journal().current_bank == Backend::BankSelector::First);
        REQUIRE(Test_EEPROM_journal().current_address == Test_EEPROM_journal().start_address + 21);
        REQUIRE(Test_EEPROM_journal().journal_state == Backend::JournalState::ValidStart);
        REQUIRE(local_store->int_item.get() == 13);
    }

    SECTION("Multiple items set and load") {
        REQUIRE(Test_EEPROM_journal().get_next_bank_start_address() == Test_EEPROM_journal().start_address + Test_EEPROM_journal().bank_size);
        local_store->int_item.set(10);
        local_store->int_item.set(11);
        local_store->int_item.set(12);

        TestStruct test_struct { 20, { 1, 2, 3, 45 } };
        NestedStruct nested_struct { test_struct, false };
        local_store->struct_item.set(test_struct);
        local_store->nested_struct_item.set(nested_struct);

        reinit_journal();
        local_store = std::make_unique<Store<TestEEPROMJournalConfigV0, TestDeprecatedEEPROMJournalItemsV0, test_migration_functions_span_v0>>();

        local_store->init();
        local_store->load_all();
        REQUIRE(Test_EEPROM_journal().get_next_bank_start_address() == Test_EEPROM_journal().start_address);
        REQUIRE(Test_EEPROM_journal().journal_state == Backend::JournalState::ValidStart);
        REQUIRE(local_store->int_item.get() == 12);
        REQUIRE(local_store->struct_item.get() == test_struct);
        REQUIRE(local_store->nested_struct_item.get() == nested_struct);
        local_store->int_item.set(14);

        local_store = std::make_unique<Store<TestEEPROMJournalConfigV0, TestDeprecatedEEPROMJournalItemsV0, test_migration_functions_span_v0>>();
        reinit_journal();
        local_store->init();
        local_store->load_all();

        REQUIRE(Test_EEPROM_journal().get_next_bank_start_address() == Test_EEPROM_journal().start_address + Test_EEPROM_journal().bank_size);
        REQUIRE(Test_EEPROM_journal().journal_state == Backend::JournalState::ValidStart);
        REQUIRE(local_store->int_item.get() == 14);
        REQUIRE(local_store->struct_item.get() == test_struct);
        REQUIRE(local_store->nested_struct_item.get() == nested_struct);
    }
}
TEST_CASE("journal::EEPROM::Config store - cold start") {
    eeprom_chip.clear();
    reinit_journal();

    auto local_store = std::make_unique<Store<TestEEPROMJournalConfigV0, TestDeprecatedEEPROMJournalItemsV0, test_migration_functions_span_v0>>();
    local_store->init();
    local_store->load_all();
    REQUIRE(Test_EEPROM_journal().current_address == Test_EEPROM_journal().start_address + 10);
    REQUIRE(Test_EEPROM_journal().journal_state == Backend::JournalState::ColdStart);
    local_store->int_item.set(42);
    local_store->int_item.set(43);

    reinit_journal();
    local_store = std::make_unique<Store<TestEEPROMJournalConfigV0, TestDeprecatedEEPROMJournalItemsV0, test_migration_functions_span_v0>>();
    local_store->init();
    local_store->load_all();
    REQUIRE(Test_EEPROM_journal().journal_state == Backend::JournalState::ValidStart);
    REQUIRE(local_store->int_item.get() == 43);
}

TEST_CASE("journal::EEPROM::Config store - error states") {
    eeprom_chip.clear();
    reinit_journal();
    auto local_store = std::make_unique<Store<TestEEPROMJournalConfigV0, TestDeprecatedEEPROMJournalItemsV0, test_migration_functions_span_v0>>();
    local_store->init();
    local_store->load_all();

    const auto break_byte = [](uint16_t address) {
        const auto broken_value = std::byte { static_cast<uint8_t>(static_cast<uint8_t>(eeprom_chip.get(address)) + 2) };
        eeprom_chip.set(address, broken_value);
    };
    const auto break_end_item = [&]() {
        break_byte(Test_EEPROM_journal().current_address + 1);
    };

    SECTION("Single valid bank") {

        SECTION("Missing end item in empty bank") {
            break_end_item();

            reinit_journal();
            local_store = std::make_unique<Store<TestEEPROMJournalConfigV0, TestDeprecatedEEPROMJournalItemsV0, test_migration_functions_span_v0>>();
            local_store->init();
            local_store->load_all();

            REQUIRE(Test_EEPROM_journal().journal_state == Backend::JournalState::CorruptedBank);
            REQUIRE(Test_EEPROM_journal().current_address == Test_EEPROM_journal().start_address + 10);

            reinit_journal();
            local_store = std::make_unique<Store<TestEEPROMJournalConfigV0, TestDeprecatedEEPROMJournalItemsV0, test_migration_functions_span_v0>>();
            local_store->init();
            local_store->load_all();

            REQUIRE(Test_EEPROM_journal().journal_state == Backend::JournalState::ValidStart);
            REQUIRE(Test_EEPROM_journal().current_address == Test_EEPROM_journal().start_address + 10);
        }

        SECTION("Missing end item with data in bank") {
            local_store->int_item.set(10);
            break_end_item();

            reinit_journal();
            local_store = std::make_unique<Store<TestEEPROMJournalConfigV0, TestDeprecatedEEPROMJournalItemsV0, test_migration_functions_span_v0>>();
            local_store->init();
            local_store->load_all();
            REQUIRE(Test_EEPROM_journal().journal_state == Backend::JournalState::MissingEndItem);
            REQUIRE(Test_EEPROM_journal().current_address == Test_EEPROM_journal().start_address + 21);
        }
    }

    SECTION("Both banks valid") {
        local_store->int_item.set(10);
        local_store->int_item.set(11);

        REQUIRE(Test_EEPROM_journal().get_current_bank_start_address() == Test_EEPROM_journal().start_address);
        reinit_journal();
        local_store = std::make_unique<Store<TestEEPROMJournalConfigV0, TestDeprecatedEEPROMJournalItemsV0, test_migration_functions_span_v0>>();
        local_store->init();
        local_store->load_all();
        REQUIRE(Test_EEPROM_journal().get_current_bank_start_address() == Test_EEPROM_journal().start_address + Test_EEPROM_journal().bank_size);
        REQUIRE(Test_EEPROM_journal().current_address == Test_EEPROM_journal().get_current_bank_start_address() + 21);

        SECTION("Missing end item, one transaction in bank") {
            break_end_item();

            reinit_journal();
            local_store = std::make_unique<Store<TestEEPROMJournalConfigV0, TestDeprecatedEEPROMJournalItemsV0, test_migration_functions_span_v0>>();
            local_store->init();
            local_store->load_all();

            REQUIRE(Test_EEPROM_journal().get_current_bank_start_address() == Test_EEPROM_journal().start_address + Test_EEPROM_journal().bank_size);

            REQUIRE(Test_EEPROM_journal().current_address == Test_EEPROM_journal().get_current_bank_start_address() + 21);
            REQUIRE(Test_EEPROM_journal().journal_state == journal::Backend::JournalState::MissingEndItem);
            REQUIRE(local_store->int_item.get() == 11);

            local_store->int_item.set(12);

            local_store.reset();
            reinit_journal();
            local_store = std::make_unique<Store<TestEEPROMJournalConfigV0, TestDeprecatedEEPROMJournalItemsV0, test_migration_functions_span_v0>>();
            local_store->init();
            local_store->load_all();

            REQUIRE(Test_EEPROM_journal().current_address == Test_EEPROM_journal().get_current_bank_start_address() + 21);
            REQUIRE(Test_EEPROM_journal().journal_state == journal::Backend::JournalState::ValidStart);
            REQUIRE(local_store->int_item.get() == 12);
        }
        SECTION("Missing end item multiple transactions in bank") {
            local_store->int_item.set(12);
            break_end_item();

            reinit_journal();
            local_store = std::make_unique<Store<TestEEPROMJournalConfigV0, TestDeprecatedEEPROMJournalItemsV0, test_migration_functions_span_v0>>();
            local_store->init();
            local_store->load_all();

            REQUIRE(Test_EEPROM_journal().get_current_bank_start_address() == Test_EEPROM_journal().start_address);
            REQUIRE(Test_EEPROM_journal().current_address == Test_EEPROM_journal().get_current_bank_start_address() + 21);
            REQUIRE(Test_EEPROM_journal().journal_state == journal::Backend::JournalState::MissingEndItem);
            REQUIRE(local_store->int_item.get() == 12);

            local_store->int_item.set(13);

            reinit_journal();
            local_store = std::make_unique<Store<TestEEPROMJournalConfigV0, TestDeprecatedEEPROMJournalItemsV0, test_migration_functions_span_v0>>();
            local_store->init();
            local_store->load_all();

            REQUIRE(Test_EEPROM_journal().get_current_bank_start_address() == Test_EEPROM_journal().start_address + Test_EEPROM_journal().bank_size);
            REQUIRE(Test_EEPROM_journal().current_address == Test_EEPROM_journal().get_current_bank_start_address() + 21);
            REQUIRE(Test_EEPROM_journal().journal_state == journal::Backend::JournalState::ValidStart);
            REQUIRE(local_store->int_item.get() == 13);
        }
        SECTION("Corrupted newer bank") {
            break_byte(Test_EEPROM_journal().get_current_bank_start_address() + Backend::BANK_HEADER_SIZE_WITH_CRC + 1);

            reinit_journal();
            local_store = std::make_unique<Store<TestEEPROMJournalConfigV0, TestDeprecatedEEPROMJournalItemsV0, test_migration_functions_span_v0>>();
            local_store->init();
            local_store->load_all();

            // Loaded from the older bank 1, then migrated back into bank 2
            REQUIRE(Test_EEPROM_journal().journal_state == journal::Backend::JournalState::ValidStart);
            REQUIRE(Test_EEPROM_journal().current_bank == Backend::BankSelector::Second);
            REQUIRE(local_store->int_item.get() == 11);

            reinit_journal();
            local_store = std::make_unique<Store<TestEEPROMJournalConfigV0, TestDeprecatedEEPROMJournalItemsV0, test_migration_functions_span_v0>>();
            local_store->init();
            local_store->load_all();

            REQUIRE(Test_EEPROM_journal().journal_state == journal::Backend::JournalState::ValidStart);
            REQUIRE(local_store->int_item.get() == 11);
        }
    }
}

constexpr std::array<int32_t, 64> default_array = { 1, 2, 3, 4, 5, 6, 7, 8, 9 };

inline journal::Backend &Small_Test_EEPROM_journal() {
    return journal::backend_instance<100, 768, get_eeprom_chip>();
}
struct TestEEPROMJournalConfigBigItem : public CurrentStoreConfig<Backend, Small_Test_EEPROM_journal> {
    StoreItem<std::array<int32_t, 64>, default_array, ItemFlags {}, 1> random_data;
};

TEST_CASE("journal::EEPROM::Bank migration during transaction") {
    eeprom_chip.clear();
    new (&Small_Test_EEPROM_journal()) Backend(100, 768, get_eeprom_chip());

    auto local_store = std::make_unique<Store<TestEEPROMJournalConfigBigItem, TestDeprecatedEEPROMJournalItemsV0, test_migration_functions_span_v0>>();
    auto data = default_array;
    data[1] = 10;
    local_store->init();
    local_store->load_all();
    REQUIRE(Small_Test_EEPROM_journal().current_address == 110);
    local_store->random_data.set(data);
    REQUIRE(Small_Test_EEPROM_journal().current_address == 373);

    data[1] = 20;
    Small_Test_EEPROM_journal().transaction_start();
    local_store->random_data.set(data);
    REQUIRE(Small_Test_EEPROM_journal().current_address == 757);
    Small_Test_EEPROM_journal().transaction_end();
    REQUIRE(Small_Test_EEPROM_journal().current_address == 757);

    new (&Small_Test_EEPROM_journal()) Backend(100, 768, get_eeprom_chip());
    local_store = std::make_unique<Store<TestEEPROMJournalConfigBigItem, TestDeprecatedEEPROMJournalItemsV0, test_migration_functions_span_v0>>();
    local_store->init();
    local_store->load_all();
    REQUIRE(Small_Test_EEPROM_journal().current_address == 757);
    REQUIRE(local_store->random_data.get() == data);
}

struct TestEEPROMJournalConfigV1 : public CurrentStoreConfig<Backend, Test_EEPROM_journal> {
    StoreItem<int32_t, default_int32_t, ItemFlags {}, 0x11> int_item;
    StoreItem<TestStruct, default_test_struct, ItemFlags {}, 0x1000> struct_item;
    StoreItem<NestedStruct, default_nested_struct, ItemFlags {}, 0x2000> nested_struct_item;
};

struct TestDeprecatedEEPROMJournalItemsV1 : public DeprecatedStoreConfig<Backend> {
    StoreItem<int32_t, default_int32_t, 0xAA> int_item_v0;
};

struct TestEEPROMJournalConfigV2 : public CurrentStoreConfig<Backend, Test_EEPROM_journal> {
    StoreItem<int32_t, default_int32_t, ItemFlags {}, 0x22> int_item;
    StoreItem<TestStruct, default_test_struct, ItemFlags {}, 0x1000> struct_item;
    StoreItem<NestedStruct, default_nested_struct, ItemFlags {}, 0x2000> nested_struct_item;
};

struct TestDeprecatedEEPROMJournalItemsV2 : public DeprecatedStoreConfig<Backend> {
    StoreItem<int32_t, default_int32_t, 0x11> int_item_v1;
    StoreItem<int32_t, default_int32_t, 0xAA> int_item_v0;
};

struct TestEEPROMJournalConfigV3 : public CurrentStoreConfig<Backend, Test_EEPROM_journal> {
    StoreItem<int32_t, default_int32_t, ItemFlags {}, 0x33> int_item;
    StoreItem<TestStruct, default_test_struct, ItemFlags {}, 0x1000> struct_item;
    StoreItem<NestedStruct, default_nested_struct, ItemFlags {}, 0x2000> nested_struct_item;
};

struct TestDeprecatedEEPROMJournalItemsV3 : public DeprecatedStoreConfig<Backend> {
    StoreItem<int32_t, default_int32_t, 0x22> int_item_v2;
    StoreItem<int32_t, default_int32_t, 0x11> int_item_v1;
    StoreItem<int32_t, default_int32_t, 0xAA> int_item_v0;
};

template <typename IntItemT>
void int_item_migration(journal::Backend &backend, uint16_t new_id) {
    typename IntItemT::value_type old_int_item { IntItemT::default_val };

    static_assert(sizeof(typename IntItemT::value_type) == 4, "");

    auto callback = [&](journal::Backend::ItemHeader header, std::array<std::byte, journal::Backend::MAX_ITEM_SIZE> &buffer) -> void {
        if (header.id == IntItemT::hashed_id) {
            memcpy(&old_int_item, buffer.data(), header.len);
        }
    };
    backend.read_items_for_migrations(callback);

    typename IntItemT::value_type new_int_item { old_int_item };

    backend.save_migration_item<typename IntItemT::value_type>(new_id, new_int_item);
}

namespace V1_deprecated_ids {
inline constexpr uint16_t int_item[] {
    0xAA,
};
}

namespace V1_migrations {
void int_item(journal::Backend &backend) {
    int_item_migration<decltype(TestDeprecatedEEPROMJournalItemsV1::int_item_v0)>(backend, 0x11);
}
} // namespace V1_migrations

static_assert(journal::has_unique_items<TestEEPROMJournalConfigV1>(), "Just added items are causing collisions");

inline constexpr journal::Backend::MigrationFunction test_migration_functions_v1[] {
    { V1_migrations::int_item, V1_deprecated_ids::int_item },
};
inline constexpr std::span<const journal::Backend::MigrationFunction> test_migration_functions_span_v1 { test_migration_functions_v1 };

namespace V2_deprecated_ids {
inline constexpr uint16_t int_item[] {
    0x11,
};
}

namespace V2_migrations {
void int_item(journal::Backend &backend) {
    int_item_migration<decltype(TestDeprecatedEEPROMJournalItemsV2::int_item_v1)>(backend, 0x22);
}
} // namespace V2_migrations

static_assert(journal::has_unique_items<TestEEPROMJournalConfigV2>(), "Just added items are causing collisions");

inline constexpr journal::Backend::MigrationFunction test_migration_functions_v2[] {
    { V1_migrations::int_item, V1_deprecated_ids::int_item },
    { V2_migrations::int_item, V2_deprecated_ids::int_item },
};
inline constexpr std::span<const journal::Backend::MigrationFunction> test_migration_functions_span_v2 { test_migration_functions_v2 };

namespace V3_deprecated_ids {
inline constexpr uint16_t int_item[] {
    0x22,
};
}

namespace V3_migrations {
void int_item(journal::Backend &backend) {
    int_item_migration<decltype(TestDeprecatedEEPROMJournalItemsV3::int_item_v2)>(backend, 0x33);
}
} // namespace V3_migrations

static_assert(journal::has_unique_items<TestEEPROMJournalConfigV3>(), "Just added items are causing collisions");

inline constexpr journal::Backend::MigrationFunction test_migration_functions_v3[] {
    { V1_migrations::int_item, V1_deprecated_ids::int_item },
    { V2_migrations::int_item, V2_deprecated_ids::int_item },
    { V3_migrations::int_item, V3_deprecated_ids::int_item },
};
inline constexpr std::span<const journal::Backend::MigrationFunction> test_migration_functions_span_v3 { test_migration_functions_v3 };

TEST_CASE("journal::EEPROM::Item migration") {
    eeprom_chip.clear();
    reinit_journal();
    auto old_store = std::make_unique<Store<TestEEPROMJournalConfigV0, TestDeprecatedEEPROMJournalItemsV0, test_migration_functions_span_v0>>();
    old_store->init();
    old_store->load_all();
    REQUIRE(Test_EEPROM_journal().journal_state == Backend::JournalState::ColdStart);
    REQUIRE(Test_EEPROM_journal().current_address == Test_EEPROM_journal().start_address + 10);

    old_store->int_item.set(10);
    REQUIRE(old_store->int_item.get() == 10);
    REQUIRE(Test_EEPROM_journal().current_address == Test_EEPROM_journal().start_address + 21);

    reinit_journal();

    SECTION("First migration") {
        auto v1_store = std::make_unique<Store<TestEEPROMJournalConfigV1, TestDeprecatedEEPROMJournalItemsV1, test_migration_functions_span_v1>>();
        v1_store->init();
        REQUIRE(Test_EEPROM_journal().journal_state != Backend::JournalState::ColdStart);
        v1_store->load_all();

        REQUIRE(Test_EEPROM_journal().journal_state == Backend::JournalState::ValidStart);
        REQUIRE(Test_EEPROM_journal().current_address == Test_EEPROM_journal().start_address + Test_EEPROM_journal().bank_size + 21);
        REQUIRE(v1_store->int_item.get() == 10);

        SECTION("Second migration") {
            auto v2_store = std::make_unique<Store<TestEEPROMJournalConfigV2, TestDeprecatedEEPROMJournalItemsV2, test_migration_functions_span_v2>>();
            v2_store->init();
            v2_store->load_all();

            REQUIRE(Test_EEPROM_journal().journal_state == Backend::JournalState::ValidStart);
            REQUIRE(Test_EEPROM_journal().current_address == Test_EEPROM_journal().start_address + 21);
            REQUIRE(v2_store->int_item.get() == 10);

            SECTION("Third migration") {
                auto v3_store = std::make_unique<Store<TestEEPROMJournalConfigV3, TestDeprecatedEEPROMJournalItemsV3, test_migration_functions_span_v3>>();
                v3_store->init();
                v3_store->load_all();

                REQUIRE(Test_EEPROM_journal().journal_state == Backend::JournalState::ValidStart);
                REQUIRE(Test_EEPROM_journal().current_address == Test_EEPROM_journal().start_address + Test_EEPROM_journal().bank_size + 21);
                REQUIRE(v3_store->int_item.get() == 10);
            }
        }
    }
}

struct StoreConfig_BFW3553 : public CurrentStoreConfig<Backend, Test_EEPROM_journal> {
    StoreItem<int32_t, default_int32_t, ItemFlags {}, 0> int_item;
};

TEST_CASE("journal::EEPROM::Regression BFW-3553") {
    eeprom_chip.clear();
    reinit_journal();
    auto &backend = Test_EEPROM_journal();

    auto store = std::make_unique<Store<StoreConfig_BFW3553, TestDeprecatedEEPROMJournalItemsV0, test_migration_functions_span_v0>>();
    store->init();
    store->load_all();

    // At start, we should be at bank 1
    const auto start_bank = backend.get_next_bank();
    REQUIRE(start_bank == Backend::BankSelector::Second);

    // Write items into the store until the bank is almost full
    int i = 0;
    {
        // Make it a single transaction, to prevent bank migration on next reinit
        auto transaction = backend.transaction_guard();

        constexpr auto single_write_size = Backend::ITEM_HEADER_SIZE + sizeof(int32_t);
        while (backend.fits_in_current_bank(single_write_size + Backend::CRC_SIZE + Backend::END_ITEM_SIZE_WITH_CRC)) {
            const auto start_free_space = backend.get_free_space_in_current_bank();
            REQUIRE(start_free_space > single_write_size);

            store->int_item.set(++i);

            // Check for unexpected bank migration
            REQUIRE(backend.get_next_bank() == start_bank);

            // Check that we've journalled exactly the amount of bytes we expected
            REQUIRE(backend.get_free_space_in_current_bank() == start_free_space - single_write_size);
        }
    }

    // Check for unexpected bank migration
    REQUIRE(backend.get_next_bank() == start_bank);

    const auto reinit_store = [&] {
        store.reset();
        reinit_journal();
        store = std::make_unique<Store<StoreConfig_BFW3553, TestDeprecatedEEPROMJournalItemsV0, test_migration_functions_span_v0>>();
        store->init();
        store->load_all();
    };

    reinit_store();

    // Check that no migration and such happened
    REQUIRE(backend.get_next_bank() == start_bank);
    REQUIRE(store->int_item.get() == i);

    // Write an item that just fits the rest of the bank - without the end item
    // This is however artificially constructed and in practice probably never happens in the real code
    {
        std::vector<std::byte> data(backend.get_free_space_in_current_bank() - Backend::ITEM_HEADER_SIZE - Backend::CRC_SIZE);
        Backend::ItemHeader header { .last_item = true, .id = 8631, .len = static_cast<uint16_t>(data.size()) };
        const auto crc = backend.calculate_crc(header, data);
        backend.current_address += backend.write_item(backend.current_address, header, data, crc);
        REQUIRE(backend.get_free_space_in_current_bank() == 0);
    }

    reinit_store();

    // Check that we still have data
    REQUIRE(store->int_item.get() == i);
    REQUIRE(backend.journal_state == Backend::JournalState::MissingEndItem);
}

struct StoreConfig_PowerLoss : public CurrentStoreConfig<Backend, Test_EEPROM_journal> {
    StoreItem<int32_t, default_int32_t, ItemFlags {}, 1> int_item;
};

TEST_CASE("journal::EEPROM::Power loss during bank migration") {
    eeprom_chip.clear();

    const auto boot = []() -> auto {
        reinit_journal();
        auto store = std::make_unique<Store<StoreConfig_PowerLoss, TestDeprecatedEEPROMJournalItemsV0, test_migration_functions_span_v0>>();
        store->init();
        store->load_all();
        return store;
    };

    int32_t last_safely_stored_value = 0;
    {
        auto store = boot();
        auto &backend = Test_EEPROM_journal();

        // prepare full bank
        const auto next_bank_before_migration = backend.get_next_bank();
        constexpr auto single_write_size = Backend::ITEM_HEADER_SIZE + sizeof(int32_t);
        for (int32_t int_value = 0; backend.fits_in_current_bank(single_write_size + Backend::CRC_SIZE + Backend::END_ITEM_SIZE_WITH_CRC); int_value++) {
            store->int_item.set(int_value);
            last_safely_stored_value = int_value;
        }
        REQUIRE(backend.get_next_bank() == next_bank_before_migration);

        // trigger migration, then power panic after init_bank
        // NOTE: PP is simulated by ignoring writes to EEPROM
        const auto write_limit = GENERATE(range(0, 50));
        eeprom_chip.set_write_limit(write_limit);
        store->int_item.set(99);
        eeprom_chip.set_write_limit(std::nullopt);
        REQUIRE(backend.get_next_bank() != next_bank_before_migration);
    }

    {
        auto store = boot();
        REQUIRE((store->int_item.get() == last_safely_stored_value || store->int_item.get() == 99));
    }
}

/// Single transaction: filler items taking exactly `filler_size` bytes (with headers), then an int item with `value`.
std::vector<std::byte> create_int_item_transaction(int32_t value, size_t filler_size = 0) {
    constexpr size_t filler_id = 1;
    constexpr size_t max_item_size = Backend::ITEM_HEADER_SIZE + 511; // data length is a 9-bit field

    static_assert(max_item_size - Backend::ITEM_HEADER_SIZE >= Backend::ITEM_HEADER_SIZE); // shortened items still fit a header
    std::vector<std::byte> transaction {};
    REQUIRE((filler_size == 0 || filler_size >= Backend::ITEM_HEADER_SIZE));
    for (size_t remaining = filler_size; remaining > 0;) {
        size_t item_size = std::min(remaining, max_item_size);
        if (const size_t rest = remaining - item_size; rest > 0 && rest < Backend::ITEM_HEADER_SIZE) {
            // Leave room for the header of the next item
            item_size -= Backend::ITEM_HEADER_SIZE;
        }
        const auto data_len = static_cast<uint16_t>(item_size - Backend::ITEM_HEADER_SIZE);
        append(transaction, Backend::ItemHeader { false, filler_id, data_len });
        transaction.insert(transaction.end(), data_len, std::byte { 0xAB });
        remaining -= item_size;
    }
    append(transaction, Backend::ItemHeader { true, 0xAA, sizeof(value) });
    append(transaction, value);
    append(transaction, crc32(0, transaction));
    return transaction;
}

TEST_CASE("journal::EEPROM::Transaction ending at the bank boundary") {
    // Only the end of bank 1 is ambiguous (it is also the start of bank 2); bank 2 guards the symmetry.
    const auto current = GENERATE(Backend::BankSelector::First, Backend::BankSelector::Second);
    const auto older = current == Backend::BankSelector::First ? Backend::BankSelector::Second : Backend::BankSelector::First;

    eeprom_chip.clear();
    reinit_journal();
    auto &backend = Test_EEPROM_journal();
    const Backend::Address current_start = backend.get_bank_start_address(current);
    const Backend::Address older_start = backend.get_bank_start_address(older);

    // The older bank holds a different value, with a proper end item
    backend.write_bank_header(older, 1);
    const uint16_t older_end = eeprom_chip.set(older_start + Backend::BANK_HEADER_SIZE_WITH_CRC, create_int_item_transaction(7));
    eeprom_chip.set(older_end, create_last_item());

    // The current bank is filled up to its very last byte by a single transaction without an end item
    backend.write_bank_header(current, 2);
    constexpr size_t last_item_size = Backend::ITEM_HEADER_SIZE + sizeof(int32_t);
    const auto transaction = create_int_item_transaction(42, backend.bank_size - Backend::BANK_HEADER_SIZE_WITH_CRC - last_item_size - Backend::CRC_SIZE);
    REQUIRE(transaction.size() == backend.bank_size - Backend::BANK_HEADER_SIZE_WITH_CRC);
    REQUIRE(eeprom_chip.set(current_start + Backend::BANK_HEADER_SIZE_WITH_CRC, transaction) == current_start + backend.bank_size);

    const auto read_older_bank = [&] {
        const Bytes bytes = eeprom_chip.get(older_start, backend.bank_size);
        return std::vector<std::byte>(bytes.begin(), bytes.end());
    };
    const auto older_bank_before = read_older_bank();

    const auto boot = [&]() {
        reinit_journal();
        auto store = std::make_unique<Store<TestEEPROMJournalConfigV0, TestDeprecatedEEPROMJournalItemsV0, test_migration_functions_span_v0>>();
        store->init();
        store->load_all();
        return store;
    };

    // The journal stays unchanged until the next write, no matter how many times we boot
    for (int i = 0; i < 2; i++) {
        auto store = boot();
        REQUIRE(store->int_item.get() == 42);
        REQUIRE(backend.get_journal_state() == Backend::JournalState::MissingEndItem);
        REQUIRE(backend.current_bank == current);
        REQUIRE(backend.get_free_space_in_current_bank() == 0);
        REQUIRE(read_older_bank() == older_bank_before);
    }

    // A write migrates to the other bank
    auto store = boot();
    store->int_item.set(43);
    REQUIRE(backend.current_bank == older);

    store = boot();
    REQUIRE(store->int_item.get() == 43);
    REQUIRE(backend.get_journal_state() == Backend::JournalState::ValidStart);
    REQUIRE(backend.current_bank == older);
}

namespace {
void no_save_migration(journal::Backend &) {}
} // namespace

inline constexpr journal::Backend::MigrationFunction test_migration_functions_no_save[] {
    { no_save_migration, V1_deprecated_ids::int_item },
};
inline constexpr std::span<const journal::Backend::MigrationFunction> test_migration_functions_span_no_save { test_migration_functions_no_save };

TEST_CASE("journal::EEPROM::Version migration into a dirty next bank") {
    eeprom_chip.clear();
    reinit_journal();
    auto &backend = Test_EEPROM_journal();

    // Version 0 data in bank 1, stale unparseable content in bank 2
    auto old_store = std::make_unique<Store<TestEEPROMJournalConfigV0, TestDeprecatedEEPROMJournalItemsV0, test_migration_functions_span_v0>>();
    old_store->init();
    old_store->load_all();
    old_store->int_item.set(10);

    const Backend::Address second_start = backend.get_bank_start_address(Backend::BankSelector::Second);
    eeprom_chip.set(second_start, std::vector<std::byte>(backend.bank_size, std::byte { 0xAB }));

    SECTION("Prepared next bank is valid and empty") {
        reinit_journal();
        backend.init_bank(Backend::BankSelector::Second, 1, true);
        const auto [state, num_of_transactions, end_of_last_transaction] = backend.validate_transactions(second_start + Backend::BANK_HEADER_SIZE_WITH_CRC);
        REQUIRE(state == Backend::BankState::Valid);
        REQUIRE(num_of_transactions == 0);
    }

    SECTION("Migration function saving nothing") {
        reinit_journal();
        auto v1_store = std::make_unique<Store<TestEEPROMJournalConfigV1, TestDeprecatedEEPROMJournalItemsV1, test_migration_functions_span_no_save>>();
        v1_store->init();
        v1_store->load_all();

        REQUIRE(backend.get_journal_state() == Backend::JournalState::ValidStart);
        REQUIRE(backend.current_bank == Backend::BankSelector::Second);
        REQUIRE(v1_store->int_item.get() == default_int32_t);
    }
}
