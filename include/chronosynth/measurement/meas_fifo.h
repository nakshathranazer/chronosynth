#ifndef CHRONOSYNTH_MEASUREMENT_MEAS_FIFO_H
#define CHRONOSYNTH_MEASUREMENT_MEAS_FIFO_H

#include <cstdint>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>

namespace chronosynth::measurement {

// ---------------------------------------------------------------------
// Task 36 – Measurement events as asynchronous interrupts.
//
// ADC writes into meas_fifo; a small FSM treats measurement_pending as an
// async interrupt request, saves context, drains the FIFO one entry per
// fetch cycle, and returns to the main loop.
//
// Storage:  128 entries × 64 bytes = 8192 bytes = 8 KB.
// ---------------------------------------------------------------------

struct MeasFifoEntry {
    static constexpr uint32_t BYTES = 64;             // 512 bits
    static constexpr uint32_t BITS  = BYTES * 8;

    uint32_t syndrome_bits = 0;
    uint64_t timestamp_ns  = 0;
    uint32_t round_id      = 0;
    uint8_t  flags         = 0;
};

struct MeasFifoConfig {
    uint32_t entry_bytes = MeasFifoEntry::BYTES;
    uint32_t depth       = 128;
};

struct MeasFifoStats {
    uint64_t pushes          = 0;
    uint64_t pops            = 0;
    uint64_t drops           = 0;   // overflow drops (FIFO full on push)
    uint64_t high_watermark  = 0;
};

class MeasurementFifo {
public:
    explicit MeasurementFifo(const MeasFifoConfig& cfg = {});

    bool push(const MeasFifoEntry& e);      // false on overflow
    bool pop(MeasFifoEntry& out);           // false on underflow

    uint32_t occupancy() const { return count_; }
    uint32_t capacity()  const { return cfg_.depth; }
    uint32_t entryBytes() const { return cfg_.entry_bytes; }
    uint64_t totalBytes() const {
        return static_cast<uint64_t>(cfg_.entry_bytes) * cfg_.depth;
    }

    bool full()  const { return count_ == cfg_.depth; }
    bool empty() const { return count_ == 0; }

    void reset();
    const MeasFifoStats& stats() const { return stats_; }

    nlohmann::json toJson() const;

private:
    MeasFifoConfig             cfg_;
    std::vector<MeasFifoEntry> buffer_;
    uint32_t                   wr_ptr_ = 0;
    uint32_t                   rd_ptr_ = 0;
    uint32_t                   count_  = 0;
    MeasFifoStats              stats_;
};

// ---------------------------------------------------------------------
// Interrupt FSM.
//
//   MAIN_LOOP --pending=1--> ISR_ENTER --1cy--> ISR_FETCH
//   ISR_FETCH: if fifo non-empty, pop and go to ISR_EXECUTE; else ISR_EXIT.
//   ISR_EXECUTE --1cy--> ISR_FETCH   (loops until FIFO drained)
//   ISR_EXIT   --1cy--> MAIN_LOOP
// ---------------------------------------------------------------------

enum class MeasFsmState : uint8_t {
    MAIN_LOOP   = 0,
    ISR_ENTER   = 1,
    ISR_FETCH   = 2,
    ISR_EXECUTE = 3,
    ISR_EXIT    = 4
};

const char* measFsmStateName(MeasFsmState s);

struct MeasInterruptConfig {
    // Reserved for future multi-cycle enter/exit; the emitted RTL uses
    // single-cycle transitions.  Kept in the config so the software model
    // and the hardware can stay in lock-step if that changes.
    uint32_t isr_enter_cycles = 1;
    uint32_t isr_exit_cycles  = 1;
};

struct MeasFsmSnapshot {
    uint64_t     cycle = 0;
    MeasFsmState state = MeasFsmState::MAIN_LOOP;

    bool isr_active                = false;
    bool entered_isr_this_cycle    = false;
    bool exited_isr_this_cycle     = false;
    bool popped_this_cycle         = false;
    bool pushed_this_cycle         = false;
    bool dropped_this_cycle        = false;

    uint32_t ctx_saves             = 0;
    uint32_t ctx_restores          = 0;
    uint32_t isr_entries_handled   = 0;

    uint32_t fifo_occupancy        = 0;
    uint64_t fifo_drops            = 0;

    std::string transition;   // e.g. "MAIN_LOOP -> ISR_ENTER", or "-"
};

class MeasurementInterruptController {
public:
    explicit MeasurementInterruptController(MeasInterruptConfig cfg = {});

    // Advance one clock cycle.
    //   measurement_pending : async interrupt request
    //   adc_valid           : ADC pushed a fresh sample this cycle
    //   adc_data            : the sample (only consumed if adc_valid)
    //   fifo                : shared with the ADC and the ISR
    MeasFsmSnapshot step(bool measurement_pending,
                         bool adc_valid,
                         const MeasFifoEntry& adc_data,
                         MeasurementFifo& fifo);

    void reset();
    MeasFsmState state() const { return state_; }
    bool isrActive() const { return state_ != MeasFsmState::MAIN_LOOP; }
    uint64_t cycleCount() const { return cycle_; }
    uint32_t entriesHandled() const { return entries_handled_; }
    uint32_t ctxSaves() const { return ctx_saves_; }
    uint32_t ctxRestores() const { return ctx_restores_; }

private:
    MeasInterruptConfig cfg_;
    MeasFsmState        state_           = MeasFsmState::MAIN_LOOP;
    uint64_t            cycle_           = 0;
    uint32_t            entries_handled_ = 0;
    uint32_t            ctx_saves_       = 0;
    uint32_t            ctx_restores_    = 0;
};

// ---------------------------------------------------------------------
// SystemVerilog emission.
// ---------------------------------------------------------------------
std::string emitMeasFifoSV(const MeasFifoConfig& cfg = {},
                           const std::string& module_prefix = "chronosynth");

std::string emitMeasIsrSV(const std::string& module_prefix = "chronosynth");

} // namespace chronosynth::measurement

#endif
