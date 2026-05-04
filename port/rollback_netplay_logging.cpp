#include "rollback_netplay_logging.h"

#include "netplay_session.h"
#include "port_log.h"

#include <algorithm>
#include <cstring>

extern "C" void rollback_crash_log_external(const char* fmt, ...);

#ifndef NDEBUG

void RollbackNetplayLogger::StageHazardState(const char* tag)
{
    RollbackStageHazardTrace trace{};

    if (!rollback_trace_stage_hazards(&trace)) {
        return;
    }

    port_log("SSB64 rollback stage: %s pupupu ws=%u ww=%u wd=%u lr=%d fb=%u/%u ff=%u/%u eye=%d mouth=%d tex=%d/%d seed=%d\n",
             tag,
             static_cast<unsigned>(trace.pupupu_whispy_status),
             static_cast<unsigned>(trace.pupupu_whispy_wind_wait),
             static_cast<unsigned>(trace.pupupu_whispy_wind_duration),
             static_cast<int>(trace.pupupu_lr_players),
             static_cast<unsigned>(trace.pupupu_flowers_back_status),
             static_cast<unsigned>(trace.pupupu_flowers_back_wait),
             static_cast<unsigned>(trace.pupupu_flowers_front_status),
             static_cast<unsigned>(trace.pupupu_flowers_front_wait),
             static_cast<int>(trace.pupupu_whispy_eyes_status),
             static_cast<int>(trace.pupupu_whispy_mouth_status),
             static_cast<int>(trace.pupupu_whispy_eyes_texture),
             static_cast<int>(trace.pupupu_whispy_mouth_texture),
             trace.random_seed);
}

void RollbackNetplayLogger::TraceDiff(const RollbackStateTrace& expected, const RollbackStateTrace& actual)
{
    if (expected.game_status != actual.game_status ||
        expected.time_remain != actual.time_remain ||
        expected.time_passed != actual.time_passed ||
        expected.random_seed != actual.random_seed ||
        expected.item_spawn_wait != actual.item_spawn_wait ||
        expected.item_force_monster_kind != actual.item_force_monster_kind ||
        expected.fighter_count != actual.fighter_count) {
        port_log("SSB64 rollback replay: TRACE battle expected status=%u time=%u/%u seed=%d spawn=%u force=%d fighters=%u actual status=%u time=%u/%u seed=%d spawn=%u force=%d fighters=%u\n",
                 expected.game_status,
                 expected.time_remain,
                 expected.time_passed,
                 expected.random_seed,
                 expected.item_spawn_wait,
                 expected.item_force_monster_kind,
                 expected.fighter_count,
                 actual.game_status,
                 actual.time_remain,
                 actual.time_passed,
                 actual.random_seed,
                 actual.item_spawn_wait,
                 actual.item_force_monster_kind,
                 actual.fighter_count);
    }

    const std::uint32_t fighter_count = std::min(expected.fighter_count, actual.fighter_count);
    for (std::uint32_t fighter_index = 0; fighter_index < fighter_count && fighter_index < 4; fighter_index++) {
        const RollbackFighterTrace& expected_fighter = expected.fighters[fighter_index];
        const RollbackFighterTrace& actual_fighter = actual.fighters[fighter_index];

        if (std::memcmp(&expected_fighter, &actual_fighter, sizeof(expected_fighter)) != 0) {
            port_log("SSB64 rollback replay: TRACE f%u expected status=%d motion=%d tics=%u dmg=%d hitlag=%u pos=(%.3f,%.3f,%.3f) vel=(%.3f,%.3f,%.3f) buttons h/t/r=%04x/%04x/%04x stick=%d,%d actual status=%d motion=%d tics=%u dmg=%d hitlag=%u pos=(%.3f,%.3f,%.3f) vel=(%.3f,%.3f,%.3f) buttons h/t/r=%04x/%04x/%04x stick=%d,%d\n",
                     fighter_index,
                     expected_fighter.status_id,
                     expected_fighter.motion_id,
                     expected_fighter.status_total_tics,
                     expected_fighter.percent_damage,
                     expected_fighter.hitlag_tics,
                     expected_fighter.translate[0],
                     expected_fighter.translate[1],
                     expected_fighter.translate[2],
                     expected_fighter.vel_air[0],
                     expected_fighter.vel_air[1],
                     expected_fighter.vel_air[2],
                     expected_fighter.button_hold,
                     expected_fighter.button_tap,
                     expected_fighter.button_release,
                     expected_fighter.stick_x,
                     expected_fighter.stick_y,
                     actual_fighter.status_id,
                     actual_fighter.motion_id,
                     actual_fighter.status_total_tics,
                     actual_fighter.percent_damage,
                     actual_fighter.hitlag_tics,
                     actual_fighter.translate[0],
                     actual_fighter.translate[1],
                     actual_fighter.translate[2],
                     actual_fighter.vel_air[0],
                     actual_fighter.vel_air[1],
                     actual_fighter.vel_air[2],
                     actual_fighter.button_hold,
                     actual_fighter.button_tap,
                     actual_fighter.button_release,
                     actual_fighter.stick_x,
                     actual_fighter.stick_y);
        }
    }
}

void RollbackNetplayLogger::NetplayInput(std::uint32_t frame,
                                         bool resimulating,
                                         char p0_source,
                                         std::uint32_t p0_hash,
                                         std::uint32_t p0_head,
                                         char p1_source,
                                         std::uint32_t p1_hash,
                                         std::uint32_t p1_head)
{
    ssb64::NetplayDebugLog("NI f=%u sim=%u p0=%c:%08x/%08x p1=%c:%08x/%08x\n",
                           frame,
                           resimulating ? 1u : 0u,
                           p0_source,
                           p0_hash,
                           p0_head,
                           p1_source,
                           p1_hash,
                           p1_head);
}

void RollbackNetplayLogger::ResimStartHash(std::uint32_t start_frame,
                                           std::uint32_t target_frame,
                                           const RollbackStateHashParts& hash)
{
    ssb64::NetplayDebugLog("RBH s=%u t=%u st=%016llx b=%016llx p0=%016llx p1=%016llx i0=%016llx w0=%016llx c=%u/%u/%u\n",
                           start_frame,
                           target_frame,
                           static_cast<unsigned long long>(hash.state),
                           static_cast<unsigned long long>(hash.battle),
                           static_cast<unsigned long long>(hash.fighters[0]),
                           static_cast<unsigned long long>(hash.fighters[1]),
                           static_cast<unsigned long long>(hash.items[0]),
                           static_cast<unsigned long long>(hash.weapons[0]),
                           hash.fighter_count,
                           hash.item_count,
                           hash.weapon_count);
}

void RollbackNetplayLogger::ResimBegin(std::uint32_t start_frame,
                                       std::uint32_t target_frame,
                                       std::uint32_t rollback_window,
                                       std::uint32_t resume_frame,
                                       std::uint32_t crash_log_start,
                                       std::uint32_t crash_log_end)
{
    ssb64::NetplayDebugLog("RB s=%u t=%u w=%u rf=%u\n",
                           start_frame,
                           target_frame,
                           rollback_window,
                           resume_frame);
    rollback_crash_log_external("JMP t=%u s=%u n=%u w=%u..%u\n",
                                target_frame,
                                start_frame,
                                (target_frame >= resume_frame) ? (target_frame - resume_frame + 1) : 0,
                                crash_log_start,
                                crash_log_end);
}

void RollbackNetplayLogger::ReplayRngMismatch(std::uint32_t frame,
                                              const RollbackStateTrace& expected_trace,
                                              const RollbackStateTrace& actual_trace,
                                              std::uint32_t mismatch_count)
{
    port_log("SSB64 rollback replay: RNG MISMATCH frame %u seed_expected=%d seed_actual=%d rng_only=%u\n",
             frame,
             expected_trace.random_seed,
             actual_trace.random_seed,
             mismatch_count);
}

void RollbackNetplayLogger::ReplayHashMismatch(std::uint32_t frame,
                                               std::uint32_t input_frame,
                                               const RollbackStateHashParts& expected_hash,
                                               const RollbackStateHashParts& actual_hash,
                                               const RollbackStateTrace& expected_trace,
                                               const RollbackStateTrace& actual_trace,
                                               std::uint64_t expected_input_hash,
                                               std::uint64_t actual_input_hash,
                                               std::uint32_t mismatch_count)
{
    port_log("SSB64 rollback replay: HASH MISMATCH frame %u input_frame=%u expected=0x%016llx actual=0x%016llx battle_expected=0x%016llx battle_actual=0x%016llx stage_expected=0x%016llx stage_actual=0x%016llx seed_expected=%d seed_actual=%d counts_expected f/i/w=%u/%u/%u counts_actual f/i/w=%u/%u/%u f0_expected=0x%016llx f0_actual=0x%016llx f1_expected=0x%016llx f1_actual=0x%016llx i0_expected=0x%016llx i0_actual=0x%016llx w0_expected=0x%016llx w0_actual=0x%016llx input_expected=0x%016llx input_actual=0x%016llx mismatches=%u\n",
             frame,
             input_frame,
             static_cast<unsigned long long>(expected_hash.state),
             static_cast<unsigned long long>(actual_hash.state),
             static_cast<unsigned long long>(expected_hash.battle),
             static_cast<unsigned long long>(actual_hash.battle),
             static_cast<unsigned long long>(expected_hash.stage),
             static_cast<unsigned long long>(actual_hash.stage),
             expected_trace.random_seed,
             actual_trace.random_seed,
             expected_hash.fighter_count,
             expected_hash.item_count,
             expected_hash.weapon_count,
             actual_hash.fighter_count,
             actual_hash.item_count,
             actual_hash.weapon_count,
             static_cast<unsigned long long>(expected_hash.fighters[0]),
             static_cast<unsigned long long>(actual_hash.fighters[0]),
             static_cast<unsigned long long>(expected_hash.fighters[1]),
             static_cast<unsigned long long>(actual_hash.fighters[1]),
             static_cast<unsigned long long>(expected_hash.items[0]),
             static_cast<unsigned long long>(actual_hash.items[0]),
             static_cast<unsigned long long>(expected_hash.weapons[0]),
             static_cast<unsigned long long>(actual_hash.weapons[0]),
             static_cast<unsigned long long>(expected_input_hash),
             static_cast<unsigned long long>(actual_input_hash),
             mismatch_count);
}

#else

void RollbackNetplayLogger::StageHazardState(const char*) {}
void RollbackNetplayLogger::TraceDiff(const RollbackStateTrace&, const RollbackStateTrace&) {}
void RollbackNetplayLogger::NetplayInput(std::uint32_t, bool, char, std::uint32_t, std::uint32_t, char, std::uint32_t, std::uint32_t) {}
void RollbackNetplayLogger::ResimStartHash(std::uint32_t, std::uint32_t, const RollbackStateHashParts&) {}
void RollbackNetplayLogger::ResimBegin(std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t) {}
void RollbackNetplayLogger::ReplayRngMismatch(std::uint32_t, const RollbackStateTrace&, const RollbackStateTrace&, std::uint32_t) {}
void RollbackNetplayLogger::ReplayHashMismatch(std::uint32_t, std::uint32_t, const RollbackStateHashParts&, const RollbackStateHashParts&, const RollbackStateTrace&, const RollbackStateTrace&, std::uint64_t, std::uint64_t, std::uint32_t) {}

#endif
