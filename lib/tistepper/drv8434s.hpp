#pragma once

#include "interface.hpp"

#include <cstdint>
#include <cassert>
#include <inplace_function.hpp>

#include <bsod.h>

namespace driver::tistepper::detail::drv8434s {
using sint = int;
using uint = unsigned int;

struct __attribute__((packed)) FaultStatus {
    uint ol : 1;
    uint tf : 1;
    uint stl : 1;
    uint ocp : 1;
    uint cpuv : 1;
    uint uvlo : 1;
    uint spi_error : 1;
    uint fault : 1;
};

struct __attribute__((packed)) DiagStatus1 {
    uint ocp_hs1_a : 1;
    uint ocp_ls1_a : 1;
    uint ocp_hs2_a : 1;
    uint ocp_ls2_a : 1;
    uint ocp_hs1_b : 1;
    uint ocp_ls1_b : 1;
    uint ocp_hs2_b : 1;
    uint ocp_ls2_b : 1;
};

struct __attribute__((packed)) DiagStatus2 {
    uint ol_a : 1;
    uint ol_b : 1;
    uint _padding1 : 1;
    uint stall : 1;
    uint stl_lrn_ok : 1;
    uint ots : 1;
    uint otw : 1;
};

struct __attribute__((packed)) Ctrl1 {
    uint _padding1 : 1;
    uint ol_mode : 1;
    uint _padding2 : 2;
    uint trq_dac : 4;
};

struct __attribute__((packed)) Ctrl2 {
    uint decay : 3;
    uint toff : 2;
    uint _padding1 : 2;
    uint en_out : 1;
};

struct __attribute__((packed)) Ctrl3 {
    uint microstep_mode : 4;
    uint spi_step : 1;
    uint spi_dir : 1;
    uint step : 1;
    uint dir : 1;
};

struct __attribute__((packed)) Ctrl4 {
    uint otw_rep : 1;
    uint otsd_mode : 1;
    uint ocp_mode : 1;
    uint en_ol : 1;
    uint lock : 3;
    uint clr_flt : 1;
};

struct __attribute__((packed)) Ctrl5 {
    uint _padding : 3;
    uint stl_rep : 1;
    uint en_stl : 1;
    uint stl_lrn : 1;
};

struct __attribute__((packed)) Ctrl6 {
    uint stall_th : 8;
};

struct __attribute__((packed)) Ctrl7 {
    uint stall_th : 4;
    uint trq_scale : 1;
    uint en_ssc : 1;
    uint rc_ripple : 2;
};

struct __attribute__((packed)) Ctrl8 {
    uint trq_count : 8;
};

struct __attribute__((packed)) Ctrl9 {
    uint trq_count : 4;
    uint rev_id : 4;
};

} // namespace driver::tistepper::detail::drv8434s

namespace driver::tistepper {

class Drv8434s : private detail::ArduinoSpiInterface<detail::AddressType::TI_ADDRESS_5_BIT> {
    static constexpr float KV = 1.32f; // Datasheet value
    float _vRef; /// current reference value

    /// Microstepping table
    static constexpr std::array MS_COUNTS { 0, 0, -1, 2, 4, 8, 16, 32, 64, 128, 256 };

public:
    using RegisterBase = detail::RegisterBase;
    using RegisterMode = detail::RegisterMode;

    struct {
        detail::Register<detail::drv8434s::FaultStatus, RegisterMode::Read, 0x00> fault;
        detail::Register<detail::drv8434s::DiagStatus1, RegisterMode::Read, 0x01> diag1;
        detail::Register<detail::drv8434s::DiagStatus2, RegisterMode::Read, 0x02> diag2;

        detail::Register<detail::drv8434s::Ctrl1, RegisterMode::ReadWrite, 0x03> ctrl1;
        detail::Register<detail::drv8434s::Ctrl2, RegisterMode::ReadWrite, 0x04> ctrl2;
        detail::Register<detail::drv8434s::Ctrl3, RegisterMode::ReadWrite, 0x05> ctrl3;
        detail::Register<detail::drv8434s::Ctrl4, RegisterMode::ReadWrite, 0x06> ctrl4;
        detail::Register<detail::drv8434s::Ctrl5, RegisterMode::ReadWrite, 0x07> ctrl5;
        detail::Register<detail::drv8434s::Ctrl6, RegisterMode::ReadWrite, 0x08> ctrl6;
        detail::Register<detail::drv8434s::Ctrl7, RegisterMode::ReadWrite, 0x09> ctrl7;
        detail::Register<detail::drv8434s::Ctrl8, RegisterMode::ReadWrite, 0x0A> ctrl8;
        detail::Register<detail::drv8434s::Ctrl9, RegisterMode::ReadWrite, 0x0B> ctrl9;
    } regs;

    /**
     * Constructor
     * @param chipSelect pin with chip select
     * @param vRef value of current reference
     */
    Drv8434s(DrvSPI &SPI, auto chipSelect, float vRef)
        : detail::ArduinoSpiInterface<detail::AddressType::TI_ADDRESS_5_BIT>(SPI, chipSelect)
        , _vRef(vRef) {}

    /// Initialize this class by fetching all register values
    void init();

    /// Write all register values
    void push();

    using detail::ArduinoSpiInterface<detail::AddressType::TI_ADDRESS_5_BIT>::transaction_busy;
    using detail::ArduinoSpiInterface<detail::AddressType::TI_ADDRESS_5_BIT>::transaction_mark_end;
    using detail::ArduinoSpiInterface<detail::AddressType::TI_ADDRESS_5_BIT>::isAlive;
    using detail::ArduinoSpiInterface<detail::AddressType::TI_ADDRESS_5_BIT>::read;
    using detail::ArduinoSpiInterface<detail::AddressType::TI_ADDRESS_5_BIT>::write;
    using detail::ArduinoSpiInterface<detail::AddressType::TI_ADDRESS_5_BIT>::modify;

    /// go over all registers and call callback with their value
    using report_func_t = void(const RegisterBase &, unsigned int addr, RegisterMode mode);
    void reportAllRegisters(stdext::inplace_function<report_func_t> callback) const;

    /// clear any latched faults
    void clearFaults() {
        modify(regs.ctrl4, [&](auto &r) {
            r.clr_flt = 1;
        });
    }

    /// enable/disable current outputs
    void setOutputEnable(bool en) {
        modify(regs.ctrl2, [&](auto &r) {
            r.en_out = en;
        });
    }

    /// get current outputs enable
    bool getOutputEnable() {
        return regs.ctrl2.value.en_out;
    }

    /// Get the current effective voltage reference
    float getCurrentVRef() const {
        return _vRef;
    }

    /// Return the effective maximum full-scale current
    float getMaxCurrentFS() const {
        return getCurrentVRef() / KV * 1000;
    }

    /// Set number of microsteps per steps, see MS_COUNTS for possible values
    void setMicrostepping(int microstepping) {
        for (unsigned int i = 0; i != MS_COUNTS.size(); i++) {
            if (MS_COUNTS[i] != microstepping) {
                continue;
            }
            modify(regs.ctrl3, [&](auto &r) {
                r.microstep_mode = i;
            });
            return;
        }
        bsod("Unsupported microstepping configuration");
    }

    /// Get current microsteps
    int getMicrostepping() const {
        assert(regs.ctrl3.value.microstep_mode >= 0 && regs.ctrl3.value.microstep_mode < MS_COUNTS.size());
        return MS_COUNTS[regs.ctrl3.value.microstep_mode];
    }

    /// raw set current settings register
    void setRunCurrentRaw(int value) {
        assert(value >= 0 && value < 16);
        modify(regs.ctrl1, [&](auto &r) {
            r.trq_dac = value;
        });
    }

    /**
     * @brief Set running full-scale current in mA.
     * @note Range, actual value etc depends on many factors, see datashet
     **/
    void setRunCurrentFS(int mA) {
        const float maxCurrent = getMaxCurrentFS();
        const float ratio = std::min<float>(mA, maxCurrent) / maxCurrent;
        int td = static_cast<int>(ratio * 16 + 0.5f); // convert 0-fullCurrent to 0-16
        td = 16 - std::clamp(td, 1, 16); // we cannot set 0 current
        setRunCurrentRaw(td);
    }

    /// Return configured running full-scale current in mA
    int getRunCurrentFS() const {
        int dac = regs.ctrl1.value.trq_dac;
        return static_cast<int>(getMaxCurrentFS() * (16 - dac) / 16);
    }

    /// Get trq_count register of driver (torque metric)
    uint16_t getTrq() {
        read(regs.ctrl8);
        read(regs.ctrl9);
        return uint16_t(regs.ctrl8.value.trq_count) | uint16_t(regs.ctrl9.value.trq_count) << 8;
    }

    /// get threshold for stall detection
    uint16_t getStallThr() const {
        bsod("not implemented");
    }

    /// set threshold for stall detection
    void setStallThr(uint16_t /*threshold*/) {
        bsod("not implemented");
    }

    /// report stall on nFault pin or not
    void enableStallOnDiag(bool enable = true) {
        modify(regs.ctrl5, [&](auto &r) {
            r.stl_rep = enable;
        });
    }

    /// set stall detection on or off
    void enableStallDetection(bool enable = true) {
        modify(regs.ctrl5, [&](auto &r) {
            r.en_stl = enable;
        });
    }

    /// Value describing microsteping position, see trinamic's MSCNT
    int MSCNT() {
        bsod("not implemented");
    }
};

} // namespace driver::tistepper
