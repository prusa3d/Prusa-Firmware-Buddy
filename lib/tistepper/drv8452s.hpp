#pragma once

#include "interface.hpp"

#include <cstdint>
#include <cassert>
#include <inplace_function.hpp>

#include <bsod.h>

namespace driver::tistepper::detail::drv8452s {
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
    uint lrn_done : 1;
    uint stall : 1;
    uint stl_lrn_ok : 1;
    uint ots : 1;
    uint otw : 1;
    uint stsl : 1;
};

struct __attribute__((packed)) DiagStatus3 {
    uint _padding1 : 2;
    uint npor : 1;
    uint _padding2 : 1;
    uint cnt_uflw : 1;
    uint cnt_oflw : 1;
    uint nhome : 1;
};

struct __attribute__((packed)) Ctrl1 {
    uint decay : 3;
    uint toff : 2;
    uint idx_rst : 1;
    uint sr : 1;
    uint en_out : 1;
};

struct __attribute__((packed)) Ctrl2 {
    uint microstep_mode : 4;
    uint spi_step : 1;
    uint spi_dir : 1;
    uint step : 1;
    uint dir : 1;
};

struct __attribute__((packed)) Ctrl3 {
    uint otw_rep : 1;
    uint otsd_mode : 1;
    uint ocp_mode : 1;
    uint tocp : 1;
    uint lock : 3;
    uint clr_flt : 1;
};

struct __attribute__((packed)) Ctrl4 {
    uint step_frq_tol : 2;
    uint frq_chg : 1;
    uint stl_rep : 1;
    uint en_stl : 1;
    uint stl_lrn : 1;
    uint tblank_time : 2;
};

struct __attribute__((packed)) Ctrl5 {
    uint stall_th : 8;
};

struct __attribute__((packed)) Ctrl6 {
    uint stall_th : 4;
    uint trq_scale : 1;
    uint dis_ssc : 1;
    uint rc_ripple : 2;
};

struct __attribute__((packed)) Ctrl7 {
    uint trq_count : 8;
};

struct __attribute__((packed)) Ctrl8 {
    uint trq_count : 4;
};

struct __attribute__((packed)) Ctrl9 {
    uint en_auto : 1;
    uint res_auto : 2;
    uint step_edge : 1;
    uint ol_t : 2;
    uint ol_mode : 1;
    uint en_ol : 1;
};

struct __attribute__((packed)) Ctrl10 {
    uint istsl : 8;
};

struct __attribute__((packed)) Ctrl11 {
    uint trq_dac : 8;
};

struct __attribute__((packed)) Ctrl12 {
    uint _padding1 : 3;
    uint tstsl_fall : 4;
    uint en_stsl : 1;
};

struct __attribute__((packed)) Ctrl13 {
    uint _padding1 : 1;
    uint vref_int_en : 1;
    uint tstsl_dly : 6;
};

struct __attribute__((packed)) Ctrl14 {
    uint _padding1 : 3;
    uint vm_adc : 5;
};

struct __attribute__((packed)) Index1 {
    uint cur_a_pos : 8;
};

struct __attribute__((packed)) Index2 {
    uint _padding : 7;
    uint cur_a_sign : 1;
};

struct __attribute__((packed)) Index3 {
    uint cur_b_pos : 8;
};

struct __attribute__((packed)) Index4 {
    uint cur_a : 2;
    uint _padding : 5;
    uint cur_b_sign : 1;
};

struct __attribute__((packed)) Index5 {
    uint cur_a : 8;
};

struct __attribute__((packed)) AtqCtrl1 {
    uint atq_cnt : 8;
};

struct __attribute__((packed)) AtqCtrl2 {
    uint atq_lrn_const1 : 3;
    uint _padding : 2;
    uint atq_cnt : 3;
};

struct __attribute__((packed)) AtqCtrl3 {
    uint atq_lrn_const1 : 8;
};

struct __attribute__((packed)) AtqCtrl4 {
    uint atq_lrn_const2 : 3;
    uint atq_lrn_min_current : 5;
};

struct __attribute__((packed)) AtqCtrl5 {
    uint atq_lrn_const2 : 8;
};

struct __attribute__((packed)) AtqCtrl6 {
    uint atq_ul : 8;
};

struct __attribute__((packed)) AtqCtrl7 {
    uint atq_ll : 8;
};

struct __attribute__((packed)) AtqCtrl8 {
    uint kp : 8;
};

struct __attribute__((packed)) AtqCtrl9 {
    uint kd : 4;
};

struct __attribute__((packed)) AtqCtrl10 {
    uint atq_avg : 3;
    uint atq_frz : 3;
    uint lrn_start : 1;
    uint atq_en : 1;
};

struct __attribute__((packed)) AtqCtrl11 {
    uint atq_trq_min : 8;
};

struct __attribute__((packed)) AtqCtrl12 {
    uint atq_trq_max : 8;
};

struct __attribute__((packed)) AtqCtrl13 {
    uint atq_d_thr : 8;
};

struct __attribute__((packed)) AtqCtrl14 {
    uint _reserved : 8;
};

struct __attribute__((packed)) AtqCtrl15 {
    uint atq_lrn_cycle_select : 2;
    uint atq_lrn_step : 2;
    uint atq_error_truncate : 4;
};

struct __attribute__((packed)) AtqCtrl16 {
    uint atq_trq_dac : 8;
};

struct __attribute__((packed)) AtqCtrl17 {
    uint _padding : 6;
    uint vm_scale : 1;
};

struct __attribute__((packed)) AtqCtrl18 {
    uint _reserved : 8;
};

} // namespace driver::tistepper::detail::drv8452s

namespace driver::tistepper {

enum class DrvChopper : int {
    SlowDecay = 0b000,
    MixedDecay30 = 0b100,
    MixedDecay60 = 0b101,
    SmartTuneDynamicDecay = 0b110,
    SmartTuneRippleControl = 0b111
};

/// Controls the current ripple in smart tune ripple control decay mode.
enum class DrvRipple : int {
    r1p = 0b00, ///< 1% ripple (default)
    r2p = 0b01, ///< 2% ripple
    r4p = 0b10, ///< 4% ripple
    r6p = 0b11, ///< 6% ripple
};

/// Controls the current sense blanking time.
enum class DrvTBlank : int {
    t1us = 0b00, ///< 1 us blanking time
    t1us5 = 0b01, ///< 1.5 us blanking time (default)
    t2us = 0b10, ///< 2 us blanking time
    t2us5 = 0b11, ///< 2.5 us blanking time
};

enum class DrvTOff : int {
    t9us5 = 0b00, ///< 9.5 us
    t19us = 0b01, ///< 19 us (default)
    t27us = 0b10, ///< 27 us
    t35us = 0b11, ///< 35 us
};

class Drv8452s : private detail::ArduinoSpiInterface<detail::AddressType::TI_ADDRESS_6_BIT> {
    /// Datasheet value
    static constexpr float KV = 0.66f;

    /// Internal vref
    static constexpr float _vRefInt = 3.3f;

    /// Absolute maximum full-scale current rating for DRV8452PWP (mA)
    static constexpr float _absMaxCurrentRatingFS = 2800.f * std::numbers::sqrt2_v<float>;

    /// current reference value
    float _vRef;

    /// Microstepping table
    static constexpr std::array MS_COUNTS { 0, 0, -1, 2, 4, 8, 16, 32, 64, 128, 256 };

    // Fixed ATQ learn values
    static constexpr uint8_t DEFAULT_ATQ_LRN_MIN_CURRENT = 128 / 8;
    static constexpr uint8_t DEFAULT_ATQ_LRN_STEP = 0b11;

public:
    using RegisterBase = detail::RegisterBase;
    using RegisterMode = detail::RegisterMode;

    struct {
        detail::Register<detail::drv8452s::FaultStatus, RegisterMode::Read, 0x00> fault;
        detail::Register<detail::drv8452s::DiagStatus1, RegisterMode::Read, 0x01> diag1;
        detail::Register<detail::drv8452s::DiagStatus2, RegisterMode::Read, 0x02> diag2;
        detail::Register<detail::drv8452s::DiagStatus3, RegisterMode::Read, 0x03> diag3;

        detail::Register<detail::drv8452s::Ctrl1, RegisterMode::ReadWrite, 0x04> ctrl1;
        detail::Register<detail::drv8452s::Ctrl2, RegisterMode::ReadWrite, 0x05> ctrl2;
        detail::Register<detail::drv8452s::Ctrl3, RegisterMode::ReadWrite, 0x06> ctrl3;
        detail::Register<detail::drv8452s::Ctrl4, RegisterMode::ReadWrite, 0x07> ctrl4;
        detail::Register<detail::drv8452s::Ctrl5, RegisterMode::ReadWrite, 0x08> ctrl5;
        detail::Register<detail::drv8452s::Ctrl6, RegisterMode::ReadWrite, 0x09> ctrl6;
        detail::Register<detail::drv8452s::Ctrl7, RegisterMode::Read, 0x0A> ctrl7;
        detail::Register<detail::drv8452s::Ctrl8, RegisterMode::Read, 0x0B> ctrl8;
        detail::Register<detail::drv8452s::Ctrl9, RegisterMode::ReadWrite, 0x0C> ctrl9;
        detail::Register<detail::drv8452s::Ctrl10, RegisterMode::ReadWrite, 0x0D> ctrl10;
        detail::Register<detail::drv8452s::Ctrl11, RegisterMode::ReadWrite, 0x0E> ctrl11;
        detail::Register<detail::drv8452s::Ctrl12, RegisterMode::ReadWrite, 0x0F> ctrl12;
        detail::Register<detail::drv8452s::Ctrl13, RegisterMode::ReadWrite, 0x10> ctrl13;
        detail::Register<detail::drv8452s::Ctrl14, RegisterMode::ReadWrite, 0x3C> ctrl14;

        detail::Register<detail::drv8452s::Index1, RegisterMode::Read, 0x11> index1;
        detail::Register<detail::drv8452s::Index2, RegisterMode::Read, 0x12> index2;
        detail::Register<detail::drv8452s::Index3, RegisterMode::Read, 0x13> index3;
        detail::Register<detail::drv8452s::Index4, RegisterMode::Read, 0x14> index4;
        detail::Register<detail::drv8452s::Index5, RegisterMode::Read, 0x15> index5;

        detail::Register<detail::drv8452s::AtqCtrl1, RegisterMode::Read, 0x1F> atq_ctrl1;
        detail::Register<detail::drv8452s::AtqCtrl2, RegisterMode::ReadWrite, 0x20> atq_ctrl2;
        detail::Register<detail::drv8452s::AtqCtrl3, RegisterMode::ReadWrite, 0x21> atq_ctrl3;
        detail::Register<detail::drv8452s::AtqCtrl4, RegisterMode::ReadWrite, 0x22> atq_ctrl4;
        detail::Register<detail::drv8452s::AtqCtrl5, RegisterMode::ReadWrite, 0x23> atq_ctrl5;
        detail::Register<detail::drv8452s::AtqCtrl6, RegisterMode::ReadWrite, 0x24> atq_ctrl6;
        detail::Register<detail::drv8452s::AtqCtrl7, RegisterMode::ReadWrite, 0x25> atq_ctrl7;
        detail::Register<detail::drv8452s::AtqCtrl8, RegisterMode::ReadWrite, 0x26> atq_ctrl8;
        detail::Register<detail::drv8452s::AtqCtrl9, RegisterMode::ReadWrite, 0x27> atq_ctrl9;
        detail::Register<detail::drv8452s::AtqCtrl10, RegisterMode::ReadWrite, 0x28> atq_ctrl10;
        detail::Register<detail::drv8452s::AtqCtrl11, RegisterMode::ReadWrite, 0x29> atq_ctrl11;
        detail::Register<detail::drv8452s::AtqCtrl12, RegisterMode::ReadWrite, 0x2A> atq_ctrl12;
        detail::Register<detail::drv8452s::AtqCtrl13, RegisterMode::ReadWrite, 0x2B> atq_ctrl13;
        // detail::Register<detail::drv8452s::AtqCtrl14, RegisterMode::ReadWrite, 0x2C> atq_ctrl14;
        detail::Register<detail::drv8452s::AtqCtrl15, RegisterMode::ReadWrite, 0x2D> atq_ctrl15;
        // detail::Register<detail::drv8452s::AtqCtrl16, RegisterMode::Read,      0x2E> atq_ctrl16;
        detail::Register<detail::drv8452s::AtqCtrl17, RegisterMode::ReadWrite, 0x2F> atq_ctrl17;
        // detail::Register<detail::drv8452s::AtqCtrl18, RegisterMode::ReadWrite, 0x30> atq_ctrl18;
    } regs;

    /**
     * Constructor
     * @param chipSelect pin with chip select
     * @param vRef value of current reference
     */
    Drv8452s(DrvSPI &SPI, auto chipSelect, float vRef)
        : detail::ArduinoSpiInterface<detail::AddressType::TI_ADDRESS_6_BIT>(SPI, chipSelect)
        , _vRef(vRef) {}

    /// Initialize this class by fetching all register values
    void init();

    /// Write all register values
    void push();

    using detail::ArduinoSpiInterface<detail::AddressType::TI_ADDRESS_6_BIT>::transaction_busy;
    using detail::ArduinoSpiInterface<detail::AddressType::TI_ADDRESS_6_BIT>::transaction_mark_end;
    using detail::ArduinoSpiInterface<detail::AddressType::TI_ADDRESS_6_BIT>::isAlive;
    using detail::ArduinoSpiInterface<detail::AddressType::TI_ADDRESS_6_BIT>::readRegister;
    using detail::ArduinoSpiInterface<detail::AddressType::TI_ADDRESS_6_BIT>::read;
    using detail::ArduinoSpiInterface<detail::AddressType::TI_ADDRESS_6_BIT>::write;
    using detail::ArduinoSpiInterface<detail::AddressType::TI_ADDRESS_6_BIT>::modify;

    /// go over all registers and call callback with their value
    using report_func_t = void(const RegisterBase &, unsigned int addr, RegisterMode mode);
    void reportAllRegisters(stdext::inplace_function<report_func_t> callback) const;

    /// clear any latched faults
    void clearFaults() {
        modify(regs.ctrl3, [&](auto &r) {
            r.clr_flt = 1;
        });
    }

    /// enable/disable current output
    void setOutputEnable(bool en) {
        modify(regs.ctrl1, [&](auto &r) {
            r.en_out = en;
        });
    }

    /// get current output enable
    bool getOutputEnable() {
        return regs.ctrl1.value.en_out;
    }

    /// Set the internal voltage reference state
    void setVRefInternal(bool vref_int_enabled) {
        modify(regs.ctrl13, [&](auto &r) {
            r.vref_int_en = vref_int_enabled;
        });
    }

    /// Return the current state of internal voltage reference
    bool getVRefInternal() const {
        return regs.ctrl13.value.vref_int_en;
    }

    /// Get the current effective voltage reference
    float getCurrentVRef() const {
        return getVRefInternal() ? _vRefInt : _vRef;
    }

    /// Return the effective maximum full-scale current by providing the current VRef
    float getMaxCurrentFS(float vref) const {
        return (vref / KV) * 1000;
    }

    /// Return the effective maximum full-scale current
    float getMaxCurrentFS() const {
        return getMaxCurrentFS(getCurrentVRef());
    }

    /// Set number of microsteps per steps, see MS_COUNTS for possible values
    void setMicrostepping(int microstepping) {
        for (unsigned int i = 0; i != MS_COUNTS.size(); i++) {
            if (MS_COUNTS[i] != microstepping) {
                continue;
            }
            modify(regs.ctrl2, [&](auto &r) {
                r.microstep_mode = i;
            });
            return;
        }
        bsod("Unsupported microstepping configuration");
    }

    /// Get current microsteps
    int getMicrostepping() const {
        assert(regs.ctrl2.value.microstep_mode >= 0 && regs.ctrl2.value.microstep_mode < MS_COUNTS.size());
        return MS_COUNTS[regs.ctrl2.value.microstep_mode];
    }

    /// Directly set running current register
    void setRunCurrentRaw(int value) {
        assert(value >= 0 && value < 256);
        modify(regs.ctrl11, [&](auto &r) {
            r.trq_dac = value;
        });
    }

    /**
     * @brief Helper function to set full-scale running current in mA, switching vRef if needed.
     * @note Range, actual value etc depends on many factors, see datashet.
     *
     * This will indirectly update the holding current if vRef is switched. When holding current is
     * enabled, an additional call to setHoldCurrentFS() is required.
     **/
    void setRunCurrentFS(int mA) {
        assert(mA <= _absMaxCurrentRatingFS);

        const float maxCurrentInt = getMaxCurrentFS(_vRefInt);
        const float maxCurrentExt = getMaxCurrentFS(_vRef);

        // prefer external vref when possible
        assert(maxCurrentInt >= maxCurrentExt);
        const bool vRefInt = (mA > maxCurrentExt);

        const float maxCurrent = (vRefInt ? maxCurrentInt : maxCurrentExt);
        assert(mA <= maxCurrent);

        const float ratio = std::min<float>(mA, maxCurrent) / maxCurrent;
        int td = static_cast<int>(ratio * 256 + 0.5f); // convert 0-fullCurrent to 0-256
        td = std::clamp(td, 1, 256) - 1; // we cannot set 0 current

        // switch vref if needed
        if (vRefInt != getVRefInternal()) {
            setVRefInternal(vRefInt);
        }

        setRunCurrentRaw(td);
        if (regs.atq_ctrl10.value.atq_en) {
            refreshAtqStall();
        }
    }

    /// Return configured running full-scale current in mA
    int getRunCurrentFS() const {
        int dac = regs.ctrl11.value.trq_dac;
        return static_cast<int>((getMaxCurrentFS() * (dac + 1)) / 256);
    }

    /// Directly set holding current register
    void setHoldCurrentRaw(int value) {
        assert(value >= 0 && value < 256);
        modify(regs.ctrl10, [&](auto &r) {
            r.istsl = value;
        });
    }

    /**
     * @brief Helper function to set holding full-scale current in mA.
     * @see enableHoldCurrent()
     * @see setHoldCurrentParams()
     *
     * Note that separate holding current needs to be enabled/configured first, and it is dependent
     * on the current vref which can be reconfigured automatically by setRunCurrentFS().
     **/
    void setHoldCurrentFS(int mA) {
        assert(mA <= _absMaxCurrentRatingFS);
        const float maxCurrent = getMaxCurrentFS();
        const float ratio = std::min<float>(mA, maxCurrent) / maxCurrent;
        int td = static_cast<int>(ratio * 256 + 0.5f); // convert 0-fullCurrent to 0-256
        td = std::clamp(td, 1, 256) - 1; // we cannot set 0 current
        setHoldCurrentRaw(td);
    }

    /// Return configured holding full-scale current in mA
    int getHoldCurrentFS() const {
        int istsl = regs.ctrl10.value.istsl;
        return static_cast<int>((getMaxCurrentFS() * (istsl + 1)) / 256);
    }

    /// enable/disable holding current
    void enableHoldCurrent(bool en = true) {
        modify(regs.ctrl12, [&](auto &r) {
            r.en_stsl = en;
        });
    }

    /**
     * @brief Return the hold current enable status
     * @see enableHoldCurrent()
     **/
    bool getEnableHoldCurrent() {
        return regs.ctrl12.value.en_stsl;
    }

    /**
     * @brief Set holding current transition parameters
     * @param delay delay [1-15] before transition to holding current occurs
     * @param fall_time [0-63] Duration of the transition
     **/
    void setHoldCurrentParams(uint8_t delay, uint8_t fall_time) {
        assert(delay > 0); // reserved
        modify(regs.ctrl13, [&](auto &r) {
            r.tstsl_dly = delay;
        });
        modify(regs.ctrl12, [&](auto &r) {
            r.tstsl_fall = fall_time;
        });
    }

    /// Get status of interpolation
    bool getInterpolation() const {
        return regs.ctrl9.value.en_auto;
    }

    /// enable intepolation between microsteps
    void enableInterpolation(bool en = true) {
        modify(regs.ctrl9, [&](auto &r) {
            r.en_auto = en;
            if (en) {
                r.res_auto = 0;
            }
        });
    }

    /// disable intepolation between microsteps
    void disableInterpolation() {
        enableInterpolation(false);
    }

    /// Get trq_count register of driver (torque metric)
    uint16_t getTrq() {
        read(regs.ctrl7);
        read(regs.ctrl8);
        return uint16_t(regs.ctrl7.value.trq_count) | uint16_t(regs.ctrl8.value.trq_count) << 8;
    }

    /// get threshold for stall detection
    uint16_t getStallThr() const {
        return uint16_t(regs.ctrl5.value.stall_th) | uint16_t(regs.ctrl6.value.stall_th) << 8;
    }

    /// set threshold for stall detection
    void setStallThr(uint16_t threshold) {
        assert(threshold >> 12 == 0);
        uint8_t threshold_up = threshold >> 8;
        uint8_t threshold_bottom = threshold & 0xFF;
        modify(regs.ctrl5, [&](auto &r) {
            r.stall_th = threshold_bottom;
        });
        modify(regs.ctrl6, [&](auto &r) {
            r.stall_th = threshold_up;
        });
    }

    /// report stall on nFault pin or not
    void enableStallOnDiag(bool enable = true) {
        modify(regs.ctrl4, [&](auto &r) {
            r.stl_rep = enable;
        });
    }

    /// return whether the step input frequency is filtered
    bool getStepFiltering() {
        read(regs.ctrl4);
        return !regs.ctrl4.value.frq_chg;
    }

    /// set step input frequency filtering status
    void setStepFiltering(bool enable = true) {
        modify(regs.ctrl4, [&](auto &r) {
            r.frq_chg = !enable;
        });
    }

    /// set stall detection on or off
    void enableStallDetection(bool enable = true) {
        modify(regs.ctrl4, [&](auto &r) {
            r.en_stl = enable;
        });
    }

    /// refresh ATQ min/max current limits after changing current
    void refreshAtqStall() {
        modify(regs.atq_ctrl11, [&](auto &r) {
            r.atq_trq_min = regs.ctrl11.value.trq_dac;
        });
        modify(regs.atq_ctrl12, [&](auto &r) {
            r.atq_trq_max = regs.ctrl11.value.trq_dac;
        });
    }

    void setupAtqStall() {
        // learning parameters
        modify(regs.atq_ctrl4, [&](auto &r) {
            r.atq_lrn_min_current = DEFAULT_ATQ_LRN_MIN_CURRENT;
        });
        modify(regs.atq_ctrl15, [&](auto &r) {
            r.atq_lrn_step = DEFAULT_ATQ_LRN_STEP;
        });

        // setup regulator to do nothing
        modify(regs.atq_ctrl6, [](auto &r) {
            r.atq_ul = 0;
        });
        modify(regs.atq_ctrl7, [](auto &r) {
            r.atq_ll = 0;
        });
        modify(regs.atq_ctrl8, [](auto &r) {
            r.kp = 1;
        });
        modify(regs.atq_ctrl9, [](auto &r) {
            r.kd = 0;
        });

        // enable ATQ
        refreshAtqStall();
        modify(regs.atq_ctrl10, [](auto &r) {
            r.atq_en = 1;
        });
    }

    uint32_t getAtqLrnConst1() {
        read(regs.atq_ctrl2);
        read(regs.atq_ctrl3);

        return (uint32_t(regs.atq_ctrl2.value.atq_lrn_const1) << 8) | regs.atq_ctrl3.value.atq_lrn_const1;
    }

    uint32_t getAtqLrnConst2() {
        read(regs.atq_ctrl4);
        read(regs.atq_ctrl5);

        return (uint32_t(regs.atq_ctrl4.value.atq_lrn_const2) << 8) | regs.atq_ctrl5.value.atq_lrn_const2;
    }

    /// Refresh and return the current ATQ stall value
    int32_t getAtqStall() {
        uint32_t value = uint32_t(readRegister(0x36)) << 24 | uint32_t(readRegister(0x37)) << 16 | uint32_t(readRegister(0x38)) << 8 | uint32_t(readRegister(0x39));
        return int32_t(value);
    }

    /// Step on both faling&raising edge, or on just on one of them (see marlin's SQUARE_STEPPING)
    void enableBothStepEdges(bool enable = true) {
        modify(regs.ctrl9, [&](auto &r) {
            r.step_edge = enable;
        });
    }

    /// get current regulator
    DrvChopper getChopperDecay() const {
        return DrvChopper(regs.ctrl1.value.decay);
    }

    /// get current off time
    DrvTOff getChopperTOff() const {
        return DrvTOff(regs.ctrl1.value.toff);
    }

    /// set current regulator
    void setChopper(DrvChopper chopper, DrvTOff t_off = DrvTOff::t19us) {
        modify(regs.ctrl1, [&](auto &r) {
            r.decay = int(chopper);
            r.toff = int(t_off);
        });
    }

    /// Convert index registers to microsteping position, see trinamic's MSCNT
    static constexpr uint16_t MSCNT(const detail::drv8452s::Index1 index1, const detail::drv8452s::Index2 index2,
        const detail::drv8452s::Index3 index3, const detail::drv8452s::Index4 index4) {
        uint8_t a = index2.cur_a_sign;
        uint8_t b = index4.cur_b_sign;
        uint8_t q = a | (b << 1);
        uint16_t res;
        switch (q) {
        case 0b11: // [BA] 1st quadrant
            res = 0 + index1.cur_a_pos;
            if (index3.cur_b_pos == 0) {
                res += 1;
            }
            break;
        case 0b01: // [BA] 2nd quandrant
            res = 256 + index3.cur_b_pos;
            if (index1.cur_a_pos == 0) {
                res += 1;
            }
            break;
        case 0b00: // [BA] 3rd quadrant
            res = 512 + index1.cur_a_pos;
            if (index3.cur_b_pos == 0) {
                res += 1;
            }
            break;
        case 0b10: // [BA] 4th quadrant
            res = 768 + index3.cur_b_pos;
            if (index1.cur_a_pos == 0) {
                res = (res + 1) % 1024;
            }
            break;
        default:
            __builtin_unreachable();
        }

        // Keep the same direction and zero as TMC
        return (1024 - res) % 1024;
    }

    /**
     * @brief Read index registers and return value describing microsteping position
     * @warning As multiple registers need to be read, MSCNT() only returns meaningful values at standstill
     * @see trinamic's MSCNT
     */
    int MSCNT() {
        // The driver doesn't support MSCNT, but it can be deduced from the INDEX registers.
        read(regs.index1);
        read(regs.index2);
        read(regs.index3);
        read(regs.index4);
        return MSCNT(regs.index1.value, regs.index2.value, regs.index3.value, regs.index4.value);
    }
};

} // namespace driver::tistepper
