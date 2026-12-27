#pragma once
// tools/gpu_mcu/hakua_gpu_mcu.hpp
// Cleanroom MIT C++20 + CUDA 13.5 GPU-Resident Persistent "Soft-MCU" Controller.
//
// Moves per-token control-plane tasks off the Windows WDDM CPU path onto a persistent
// GPU control block (1 SM):
//   1. Grammar MoE / GBNF GPU Warp Bitmask FSM
//   2. On-GPU Argmax / Sampling
//   3. On-GPU Speculative Draft Verify (MTP / DFlash-2) + EOS Stop Check
//   4. On-GPU O(1) KV Epoch Rebase Trigger + Batched N-token Host Notification

#include <cstdint>

namespace hakua::mcu {

enum class McuCmdKind : uint32_t {
    Idle = 0,
    RunDecodeBatch = 1,   // Run up to `batch_tokens` steps without waking host CPU
    Shutdown = 2,
};

struct alignas(64) McuControlBlock {
    // Host -> GPU doorbell
    volatile uint32_t cmd_seq;
    volatile uint32_t cmd_kind;
    volatile uint32_t batch_tokens;
    volatile uint32_t vocab_size;
    volatile uint32_t eos_token;
    volatile uint32_t grammar_state;
    volatile uint32_t rebase_interval;
    volatile uint32_t start_pos;

    // GPU -> Host completion status
    volatile uint32_t done_seq;
    volatile uint32_t tokens_emitted;
    volatile uint32_t draft_accepted;
    volatile uint32_t rebase_count;
    volatile uint32_t stopped_on_eos;
    volatile uint32_t final_grammar_state;
    volatile uint64_t mcu_cycles;
};

// Lightweight GPU-resident Grammar FSM transition table (4 states, 32-bit vocab masks per word)
struct GrammarFsmConfig {
    uint32_t num_states = 4;
    uint32_t mask_words = 0;  // ceil(vocab_size / 32)
    // d_allow_masks: [num_states * mask_words] (bit=1 => token allowed)
    // d_next_state:  [num_states * vocab_size] (next FSM state given emitted token)
    const uint32_t* d_allow_masks = nullptr;
    const uint32_t* d_next_state = nullptr;
};

}  // namespace hakua::mcu
