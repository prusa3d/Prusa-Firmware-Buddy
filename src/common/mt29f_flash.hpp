/// @file
/// Driver for the MT29F series SPI NAND flash memories.
///
/// Presents a flat byte-address interface over the NAND page/block
/// structure. On-die ECC is used; uncorrectable errors are reported
/// via fetch_error().
#pragma once

#include "flash_storage_error.hpp"
#include "spi_flash_bus.hpp"
#include <array>
#include <cstdint>

namespace buddy::hw {
class OutputPin;
}

class Mt29fFlash {
public:
    static constexpr uint32_t page_size = 4096;
    /// A page must be written in a single program op: PROGRAM LOAD resets the chip
    /// cache to all-FF, so a second program of the same page corrupts its ECC
    static constexpr uint32_t prog_size = page_size;
    static constexpr uint32_t pages_per_block = 64;
    static constexpr uint32_t blocks_per_die = 2048;
    static constexpr uint32_t num_dies = 2;
    static constexpr uint32_t block_size = page_size * pages_per_block; // 256KB
    /// Minimum number of valid blocks specified by the datasheet (any more
    /// means a faulty chip).
    static constexpr uint32_t max_bad_blocks = num_dies * blocks_per_die - 4016;

    static Mt29fFlash &instance();

    /// Initialize the device. Returns true on success.
    [[nodiscard]] bool init();

    /// True after a successful init()
    [[nodiscard]] bool is_initialized() const { return initialized; }

    void read(uint32_t addr, uint8_t *data, uint32_t len);
    void program(uint32_t addr, const uint8_t *data, uint32_t len);
    /// Refuses to erase a block carrying the bad-block mark and reports
    /// flash_err_bad_block: the erase would wipe the mark, which cannot
    /// be restored. Blocks that fail the erase, and blocks remembered from
    /// an earlier program failure, are marked bad.
    void erase_block(uint32_t addr);
    void chip_erase();

    [[nodiscard]] uint32_t erase_block_size() const { return block_size; }
    [[nodiscard]] uint32_t block_count() const { return blocks_per_die * num_dies; }
    [[nodiscard]] uint32_t capacity() const { return erase_block_size() * block_count(); }

    void set_error(int error);
    /// Fetch and clear error of a previous operation; 0 if none.
    /// Blocks that fail to erase/program report flash_err_bad_block.
    [[nodiscard]] int fetch_error();

private:
    SpiFlashBus &bus;
    const buddy::hw::OutputPin &cs;

    uint8_t current_die = 0;
    int current_error = 0;
    bool initialized = false;

    /// Blocks that failed to program, to be marked bad on their next erase:
    /// marking at failure time would destroy page 0 of the block while
    /// littlefs still reads it to relocate the data. Lossy by design - an
    /// entry dropped when full or lost on reboot fails again and is re-added.
    static constexpr uint16_t pending_bad_none = 0xffff;
    std::array<uint16_t, 8> pending_bad;

    struct Address {
        uint8_t die;
        uint32_t block;
        uint32_t page;
        uint16_t col;
    };

    Mt29fFlash(SpiFlashBus &bus, const buddy::hw::OutputPin &cs);

    void unlock_bus();
    void select_die(uint8_t die);
    void write_enable();
    [[nodiscard]] uint8_t get_feature(uint8_t addr);
    void set_feature(uint8_t addr, uint8_t value);
    [[nodiscard]] bool wait_busy();
    [[nodiscard]] bool check_ecc();

    [[nodiscard]] static Address decompose(uint32_t addr);

    void read_page(const Address &a, uint8_t *data, uint16_t len);
    void program_page(const Address &a, const uint8_t *data, uint16_t len);
    [[nodiscard]] bool is_marked_bad(const Address &a);
    void mark_bad(const Address &a);
    /// Remember a block that failed to program (see pending_bad)
    void pending_bad_add(const Address &a);
    /// True if the block awaits its bad-block mark; clears the entry
    [[nodiscard]] bool pending_bad_take(const Address &a);
};
