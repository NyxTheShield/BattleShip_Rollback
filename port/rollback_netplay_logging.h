#pragma once

#include "rollback_state.h"

#include "netplay_session.h"
#include "port_log.h"

#include <algorithm>
#include <cstdint>
#include <cstring>

class RollbackNetplayLogger {
public:
    static void StageHazardState(const char* tag);
    static void TraceDiff(const RollbackStateTrace& expected, const RollbackStateTrace& actual);
    static void NetplayInput(std::uint32_t frame,
                             bool resimulating,
                             char p0_source,
                             std::uint32_t p0_hash,
                             std::uint32_t p0_head,
                             char p1_source,
                             std::uint32_t p1_hash,
                             std::uint32_t p1_head);
    static void ResimStartHash(std::uint32_t start_frame,
                               std::uint32_t target_frame,
                               const RollbackStateHashParts& hash);
    static void ResimBegin(std::uint32_t start_frame,
                           std::uint32_t target_frame,
                           std::uint32_t rollback_window,
                           std::uint32_t resume_frame,
                           std::uint32_t crash_log_start,
                           std::uint32_t crash_log_end);
    static void ReplayRngMismatch(std::uint32_t frame,
                                  const RollbackStateTrace& expected_trace,
                                  const RollbackStateTrace& actual_trace,
                                  std::uint32_t mismatch_count);
    static void ReplayHashMismatch(std::uint32_t frame,
                                   std::uint32_t input_frame,
                                   const RollbackStateHashParts& expected_hash,
                                   const RollbackStateHashParts& actual_hash,
                                   const RollbackStateTrace& expected_trace,
                                   const RollbackStateTrace& actual_trace,
                                   std::uint64_t expected_input_hash,
                                   std::uint64_t actual_input_hash,
                                   std::uint32_t mismatch_count);
};

#ifndef NDEBUG
#define ROLLBACK_DEBUG_LOG(...) do { __VA_ARGS__; } while (0)
#else
#define ROLLBACK_DEBUG_LOG(...) do {} while (0)
#endif
