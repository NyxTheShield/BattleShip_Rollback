#pragma once

#include <cstddef>
#include <cstdint>

constexpr std::size_t kRollbackMaxControllers = 4;
constexpr std::size_t kRollbackMaxPadBytes = 64;

struct RollbackInputFrame {
    std::uint32_t frame;
    std::uint32_t valid_mask;
    std::uint32_t pad_count;
    std::uint8_t pads[kRollbackMaxControllers][kRollbackMaxPadBytes];
};

struct RollbackNetplayStats {
    std::uint32_t resim_passes;
    std::uint32_t resim_failures;
    std::uint32_t hash_mismatches;
    std::uint32_t pace_stalls;
    std::uint32_t pace_stall_streak;
    std::uint32_t pace_stall_max_streak;
};

void rollback_netplay_init();
void rollback_netplay_shutdown();

void rollback_netplay_set_enabled(bool enabled);
bool rollback_netplay_is_enabled();
bool rollback_netplay_is_battle_active();
void rollback_netplay_set_record_netplay_replays(bool enabled);
bool rollback_netplay_get_record_netplay_replays();

void rollback_netplay_begin_frame(std::uint32_t host_frame);
bool rollback_netplay_should_stall_frame();
std::uint32_t rollback_netplay_get_pace_sleep_us();
std::uint32_t rollback_netplay_consume_timesync_sleep_us();
void rollback_netplay_submit_last_local_input();
void rollback_netplay_poll_synced_match_start();
void rollback_netplay_capture_pads(void* pads, std::size_t pad_count, std::size_t pad_stride);
void rollback_netplay_end_frame(std::uint32_t host_frame);
void rollback_log_external(const char* fmt, ...);
void rollback_netplay_resend_local_input();
extern "C" void rollback_crash_log_external(const char* fmt, ...);
extern "C" int rollback_crash_log_is_active(void);
extern "C" int rollback_crash_log_weapon_info_enabled(void);
extern "C" int rollback_crash_log_anim_info_enabled(void);
extern "C" int rollback_crash_log_effect_info_enabled(void);
extern "C" int rollback_crash_log_item_info_enabled(void);
extern "C" int rollback_crash_log_particle_info_enabled(void);
extern "C" int rollback_crash_log_allocator_info_enabled(void);
extern "C" int rollback_crash_log_sanitize_info_enabled(void);
extern "C" int rollback_crash_log_camera_info_enabled(void);
extern "C" int rollback_crash_log_audio_info_enabled(void);
extern "C" int rollback_crash_log_rng_info_enabled(void);
extern "C" int rollback_crash_log_state_info_enabled(void);
extern "C" std::uint32_t rollback_netplay_get_battle_frame(void);
extern "C" std::uint32_t rollback_netplay_get_host_frame(void);
extern "C" RollbackNetplayStats rollback_netplay_get_stats(void);
extern "C" int rollback_netplay_is_resim_active(void);
extern "C" std::uint32_t rollback_netplay_get_resim_start_frame(void);
extern "C" std::uint32_t rollback_netplay_get_resim_target_frame(void);
extern "C" int rollback_vfx_disabled(void);
extern "C" int rollback_effect_gobjs_disabled(void);
extern "C" int rollback_particles_disabled(void);
extern "C" int rollback_effect_render_disabled(void);

extern "C" void rollback_netplay_capture_game_pads(void* pads, std::size_t pad_count, std::size_t pad_stride);
extern "C" void rollback_netplay_capture_game_controllers(void* controllers, std::size_t controller_count, std::size_t controller_stride);

bool rollback_netplay_start_recording_session();
bool rollback_netplay_load_recording_session(const char* replay_path);
bool rollback_netplay_load_stress_test_session(const char* replay_path);
bool rollback_netplay_start_synced_match(std::uint32_t p1_character,
                                         std::uint32_t p2_character,
                                         std::uint32_t stocks,
                                         std::uint32_t frame_delay,
                                         std::uint32_t local_player_index);

bool rollback_netplay_get_latest_input(RollbackInputFrame* out_frame);
bool rollback_netplay_load_state_for_frame(std::uint32_t frame);
