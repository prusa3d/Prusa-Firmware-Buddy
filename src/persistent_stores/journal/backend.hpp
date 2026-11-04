#pragma once
#include <inplace_function.hpp>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <optional>
#include <freertos/mutex.hpp>
#include <mutex>
#include <span>
#include <atomic>
#include <storage_drivers/storage.hpp>
#include <type_traits>
#include <journal/concepts.hpp>
#include <utils/byte_utils.hpp>
#include <bsod/bsod.h>

namespace journal {

/**
 * This class does the most of work for the Journal eeprom.
 *
 * The eeprom part given to the backend is split to two banks. Each bank has header which contains header and transactions.
 *
 * Transaction can have 1 to N items. Last item in transaction has LastItem flag set to true and that means that 4 bytes after the data is CRC of the transaction
 *
 *  +------------+              +-------------+
 *  | ItemHeader |              | Transaction |
 *  +------------+              +-------------+
 *  | LastItem   |              |   Items     |
 *  | Id         |              |     .       |
 *  | DataLen    |              |     .       |
 *  +------------+              |     .       |
 *  | Data       |              |  LastItem   | <- has LastItem set to true
 *  +------------+              +-------------+
 *                              | CRC32       |
 *                              +-------------+
 *
 * When we reach the end of bank or there is more than one transaction or we have migrated item in the configuration store we will migrate the bank to the next bank.
 * This means we will create a transaction in the next bank, which contains all non default values.
 */
class Backend {
public:
    using Address = uint16_t;
    using Offset = uint16_t;
    using Id = uint16_t;
    using BankSequenceId = uint32_t;

    enum class JournalState {
        ColdStart,
        ValidStart,
        MissingEndItem,
        CorruptedBank,
    };

    static constexpr Id LAST_ITEM_ID = 0x0F;
    static constexpr size_t MAX_ITEM_SIZE = 512;
    static constexpr auto RESERVED_IDS = std::to_array<Id>({ LAST_ITEM_ID });

    /**
     * @brief Array of these is passed in init to be run in order of oldest -> newest. The journal is scanned in search of deprecated_ids and if it finds them, it is marked that 'this and all newer migration functions need to be run'.
     *
     */
    struct MigrationFunction {
        using MigrationFnT = void (*)(Backend &backend);
        MigrationFnT migration_fn;
        std::span<const Id> deprecated_ids;
    };

    struct [[gnu::packed]] ItemHeader {
        bool last_item : 1;
        unsigned int id : 14;
        uint16_t len : 9;
    };
    static_assert(sizeof(ItemHeader) == 3);

    static constexpr uint16_t CURRENT_VERSION = 1;
    struct [[gnu::packed]] BankHeader {
        uint32_t sequence_id;
        uint16_t version;

        bool operator==(const BankHeader &) const = default;
    };
    static_assert(sizeof(BankHeader) == 6);

    enum class BankState {
        Valid, // found ending item or at least one item
        MissingEndItem,
        Corrupted, // no valid transaction present
    };

    enum class BankSelector {
        First,
        Second
    };

    struct MultipleTransactionValidationResult {
        BankState state;
        uint16_t num_of_transactions;
        uint16_t end_of_last_transaction;
    };
    struct TransactionValidationResult {
        uint16_t address;
        uint16_t transaction_len;
        uint16_t num_of_items;
    };
    struct ItemLoadResult {
        ItemHeader header;
        WritableBytes data;
    };

    struct BanksState {
        BankHeader main_bank;
        BankSelector main_bank_selector;

        std::optional<BankHeader> secondary_bank;
        std::optional<BankSelector> secondary_bank_selector;
    };

    using CRCType = uint32_t;

    static constexpr ItemHeader LAST_ITEM_STOP = { .last_item = true, .id = LAST_ITEM_ID, .len = 0 };
    static constexpr size_t ITEM_HEADER_SIZE = sizeof(ItemHeader);
    static constexpr size_t BANK_HEADER_SIZE = sizeof(BankHeader);
    static constexpr size_t CRC_SIZE = sizeof(CRCType);
    static constexpr size_t END_ITEM_SIZE_WITH_CRC = ITEM_HEADER_SIZE + CRC_SIZE;
    static constexpr size_t BANK_HEADER_SIZE_WITH_CRC = BANK_HEADER_SIZE + CRC_SIZE;

    using CallbackFunction = stdext::inplace_function<void(ItemHeader, std::array<std::byte, MAX_ITEM_SIZE> &)>;

    struct Transaction {
        enum class Type {
            bank_migration, // bank flipping
            transaction, // writing to normal bank
            version_migration, // writing to the next bank (needed during migrations from older version)
        };

        Backend &backend;

        Type type = Type::transaction;
        Address last_item_address;
        CRCType crc = 0;
        CRCType last_item_crc = 0;
        ItemHeader last_item_header = { true, 0, 0 };
        uint16_t item_count = 0;
        // The user transactions / non-migration ones can be initiated by
        // multiple threads concurrently. We merge them in such case, as these
        // transactions are mostly just optimizing the storage space on the
        // eeprom.
        //
        // Ref count specifies how many there are concurrently. When dropping
        // to 0, we destroy the object.
        //
        // Unused and not tracked for other types.
        uint16_t ref_count = 1;

        Transaction(Type type, Backend &backend);
        ~Transaction();
        void calculate_crc(Id id, const Bytes &data);
        void store_item(Id id, const Bytes &data);
    };

    /**
     * @brief Helper type for TransactionGuards
     *
     * @tparam (Backend::*StartFnc)()
     * @tparam (Backend::*EndFnc)()
     */
    template <void (Backend::*StartFnc)(), void (Backend::*EndFnc)()>
    struct [[nodiscard]] TransactionRAII {
        TransactionRAII(Backend &backend_)
            : backend(backend_) {
            (backend.*StartFnc)();
        }
        ~TransactionRAII() {
            (backend.*EndFnc)();
        }

        TransactionRAII(const TransactionRAII &other) = delete;
        TransactionRAII(TransactionRAII &&other) = delete;
        TransactionRAII &operator=(const TransactionRAII &other) = delete;
        TransactionRAII &operator=(TransactionRAII &&other) = delete;

        Backend &backend;
    };

    /**
     * @brief Reads all items from the current bank and executes callback with stored the header and binary data
     *
     * @param callback
     */
    void read_all_current_bank_items(const CallbackFunction &callback);
    /**
     * @brief   Reads all items from both banks and executes callback with the stored header and binary data. This is meant to be used by migrating functions from older versions, otherwise this will read 'old' data rather than 'temporary migrated data'.
     *
     * @param callback
     */
    void read_items_for_migrations(const CallbackFunction &callback);

    /**
     * @brief If needed to initialize without having state set to cold_start, this will override the cold_start to valid_start
     *
     */
    void override_cold_start_state();

    /**
     * @brief Shorthand meant for migrating functions to easily save data.
     *
     * @tparam T - intentionally prevented from being automatically deduced, it has bitten us before - see BFW-5938.
     * We need precise control over the type of the items that we're saving,
     * because if the record size does not match the expected value type size of a config store item,
     * bsods happen (or even worse, they do not happen and the printer just doesn't boot).
     *
     * So we're enforcing explicit specification of T to prevent accidental wrong type deductions,
     * for example "0" being deduced as int, when the record type is uint8_t.
     *
     * @param hashed_id
     * @param item_to_be_saved
     */
    template <typename T>
    void save_migration_item(Id hashed_id, const std::type_identity_t<T> &item_to_be_saved) {
        static_assert(sizeof(T) <= MAX_ITEM_SIZE, "Trying to save an item too big");
        debug_assert(transaction.has_value() && transaction->type == Transaction::Type::version_migration); // migrating transaction must be in progress
        save(hashed_id, trivial_as_bytes(item_to_be_saved));
    }

private:
#ifdef EEPROM_UNITTEST
public:
#endif

    void transaction_start();
    void transaction_end();
    using TransactionGuard = TransactionRAII<&Backend::transaction_start, &Backend::transaction_end>;

    void bank_migration_start();
    void bank_migration_end();
    using BankMigrationGuard = TransactionRAII<&Backend::bank_migration_start, &Backend::bank_migration_end>;
    BankMigrationGuard bank_migration_guard();

    void version_migration_start();
    void version_migration_end();
    using VersionMigratingTransactionGuard = TransactionRAII<&Backend::version_migration_start, &Backend::version_migration_end>;
    VersionMigratingTransactionGuard version_migration_guard();

    std::optional<Transaction> transaction = std::nullopt;
    std::optional<Transaction> bank_migration = std::nullopt;
    const Address start_address;
    Offset bank_size;

    /// The bank `current_address` belongs to
    BankSelector current_bank = BankSelector::First;

    /// Where the next item of the current bank will be stored (without the end item).
    /// Points one past the bank's end if the bank is really full. Writes keep one byte of reserve,
    /// so this indicates corruption.
    Address current_address = 0;

    /// Same as `current_address`, but for the next bank (needed for version migration transactions)
    Address current_next_address = 0;

    /// Increases with each bank migration (persistent across restarts)
    uint32_t current_bank_id = 0;

    /**
     * @brief Generates intermediary transactions of migration functions into the next bank
     * @param migration_functions array of previous 'migration versions' that will run (and all following functions) if one of deprecated_ids is found in the journal
     *
     * @return true if found a deprecated item
     */

    bool generate_version_migration_intermediaries(std::span<const MigrationFunction> migration_functions);

    /**
     * @brief Finds the oldest index of migration version in the migration_functions span.
     *
     * @param migration_functions migration versions
     * @return returns min index into migration_functions that has at least one of deprecated_ids found in current bank
     */
    size_t find_oldest_version_migration_index(std::span<const MigrationFunction> migration_functions);

    /**
     * @brief Loads migrated intermediary data from the next bank into RAM mirror
     *
     * @param update_function
     */
    void load_version_migrated_data(const UpdateFunction &update_function);

    JournalState journal_state = JournalState::ValidStart;

    stdext::inplace_function<void(void)> dump_callback;
    configuration_store::Storage &storage;

    freertos::Mutex mutex;

    static std::optional<BankHeader> validate_bank_header(const Bytes &data);

    std::optional<ItemLoadResult> load_item(Address address, Offset free_space, const WritableBytes &buffer);
    void load_items(Address address, Offset len_of_transactions, const UpdateFunction &update_function);

    /**
     * @brief Reads all items in the given range
     *
     * @param address Where to start reading
     * @param free_space Where to stop reading
     * @param fnc Function to be executed with every read item
     */
    void read_all_items(Address address, Offset free_space, const CallbackFunction &fnc);
    std::optional<Offset> map_over_transaction_unchecked(const Address address, const Offset free_space, const CallbackFunction &fnc);
    /**
     * @attention fnc callback can be called with invalid data
     * the callback results are valid only if the returned value has value
     * currently only used to validate and count items in transactions
     */
    std::optional<Offset> map_over_transaction(const Address address, const Offset free_space, CallbackFunction fnc);
    std::optional<TransactionValidationResult> get_next_transaction(Address address, const Offset free_space);
    MultipleTransactionValidationResult validate_transactions(const Address address);

    std::optional<CRCType> get_crc(const Address address, const Offset free_space);
    static std::optional<CRCType> get_crc(Bytes data);
    static CRCType calculate_crc(const Backend::ItemHeader &, const Bytes &data, CRCType crc = 0);

    void prepare_bank(const BankSelector bank, uint32_t id, bool is_next_bank = false);
    void write_bank_header(const BankSelector bank, uint32_t id);
    void init_bank(const BankSelector bank, uint32_t id, bool is_next_bank = false);
    std::optional<Backend::BanksState> choose_bank() const;
    void migrate_bank();

    bool fits_in_current_bank(uint16_t size) const;

    /// Free space in `bank` after the absolute `address`, which must belong to that bank (or be one past its end).
    /// The last byte of the bank is never used.
    uint16_t get_free_space_in_bank(BankSelector bank, Address address) const;
    uint16_t get_free_space_in_current_bank() const {
        return get_free_space_in_bank(current_bank, current_address);
    }

    Address get_bank_start_address(const BankSelector selector) const;
    inline Address get_current_bank_start_address() const {
        return get_bank_start_address(current_bank);
    }

    [[nodiscard]] Address get_next_bank_start_address() const;
    BankSelector get_next_bank() const;

    uint16_t write_item(Address address, Backend::ItemHeader, const Bytes &data, std::optional<CRCType> crc);
    /// Returns the number of bytes written; 0 if the end item doesn't fit into `bank`.
    uint16_t write_end_item(BankSelector bank, Address address);
    void store_single_item(Id id, const Bytes &data);

public:
    void load_all(const UpdateFunction &update_function, const std::span<const MigrationFunction> &migration_functions);

    void init(const DumpCallback &callback);

    void save(uint16_t id, const Bytes &data);

    std::unique_lock<freertos::Mutex> lock();
    JournalState get_journal_state() const;

    /**
     * @brief In case there's gonna be multiple writes in succession,  all the writes can be put into one transaction by starting a transaction via this guard and releasing the guard once the transaction is done
     *
     */
    TransactionGuard transaction_guard();

    /// Forces a migration of the current bank to the next one.
    /// This should be used by debug code only.
    void trigger_bank_migration();

    Backend(uint16_t offset, uint16_t size, configuration_store::Storage &storage);
    Backend(const Backend &other) = delete;
    Backend(Backend &&other) = delete;
    Backend &operator=(const Backend &other) = delete;
    Backend &operator=(Backend &&other) = delete;

public:
    auto item_write_count() const {
        return item_write_count_.load(std::memory_order_relaxed);
    }

    auto bank_migration_count() const {
        return bank_migration_count_.load(std::memory_order_relaxed);
    }

private:
    /// Increases with every item write outside of bank migrations
    std::atomic<uint32_t> item_write_count_ = 0;

    /// Number of migrations done since printer start - metric
    std::atomic<uint32_t> bank_migration_count_ = 0;
};

template <uint16_t ADDRESS, uint16_t SIZE, configuration_store::Storage &(storage)()>
inline Backend &backend_instance() {
    static Backend eepromJournal { ADDRESS, SIZE, storage() };
    return eepromJournal;
}
} // namespace journal
