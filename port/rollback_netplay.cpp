#include "rollback_netplay.h"

#include "netplay_session.h"
#include "port_log.h"
#include "rollback_netplay_logging.h"
#include "rollback_state.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <ctime>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

#ifndef _Static_assert
#define _Static_assert static_assert
#endif

extern "C" {
int port_diag_is_vs_battle_playable(void);
void port_diag_reset_rollback_rng(void);
void port_diag_set_rollback_rng(int seed);
void port_diag_reset_rollback_stage(void);
int port_diag_start_rollback_vs_battle(int p1_kind, int p2_kind, int stocks);
}

namespace {

constexpr std::size_t kRollbackInputHistorySize = 120;
constexpr std::size_t kRollbackPendingRecordHistorySize = 8192;
constexpr std::uint32_t kNetplayTimeSyncWindowFrames = 40;

struct RollbackFrameSlot {
    bool has_input;
    bool has_snapshot;
    bool has_predicted_netplay_input;
    RollbackInputFrame input;
    RollbackInputFrame game_input;
    RollbackSnapshot* snapshot;
};

struct RollbackReplayFrame {
    RollbackInputFrame input;
    RollbackStateHashParts hash;
    RollbackStateTrace trace;
};

struct RollbackPendingReplayFrame {
    bool valid;
    bool has_predicted_netplay_input;
    std::uint32_t frame;
    RollbackReplayFrame replay_frame;
};

struct RollbackNetplayState {
    bool enabled;
    bool battle_active;
    bool was_battle_active;
    bool battle_rng_seeded;
    bool allocation_failed;
    std::uint32_t host_frame;
    std::uint32_t battle_frame;
    std::uint32_t saved_snapshots;
    std::uint32_t failed_saves;
    std::uint32_t delayed_input_logs;
    std::uint32_t last_recorded_frame;
    std::uint32_t last_pending_record_frame;
    std::uint32_t next_record_commit_frame;
    std::uint32_t next_hash_commit_frame;
    bool recording_active;
    bool playback_active;
    bool record_header_written;
    std::uint32_t playback_hash_mismatches;
    std::uint32_t playback_rng_only_mismatches;
    std::uint32_t playback_hash_matches;
    bool rollback_simulation_active;
    std::uint32_t rollback_simulation_start;
    std::uint32_t rollback_simulation_target;
    std::uint32_t rollback_simulation_passes;
    std::uint32_t rollback_simulation_failures;
    bool stress_test_enabled;
    std::uint32_t stress_test_next_target;
    std::uint32_t stress_test_interval;
    std::uint32_t stress_test_window;
    bool crash_log_window_enabled;
    std::uint32_t crash_log_start;
    std::uint32_t crash_log_end;
    bool disable_vfx;
    bool disable_effect_gobjs;
    bool disable_particles;
    bool disable_effect_render;
    bool log_weapon_info;
    bool log_anim_info;
    bool log_effect_info;
    bool log_item_info;
    bool log_particle_info;
    bool log_allocator_info;
    bool log_sanitize_info;
    bool log_camera_info;
    bool log_audio_info;
    bool log_rng_info;
    bool log_state_info;
    std::uint32_t p1_character;
    std::uint32_t p2_character;
    std::uint32_t stocks;
    bool netplay_match_active;
    std::uint32_t netplay_local_player_index;
    std::uint32_t netplay_frame_delay;
    std::uint32_t netplay_hash_audit_until;
    std::uint32_t netplay_debug_input_log_start;
    std::uint32_t netplay_debug_input_log_end;
    bool netplay_has_local_input_submit_frame;
    std::uint32_t netplay_last_local_input_submit_frame;
    bool netplay_has_local_input_producer_frame;
    std::uint32_t netplay_next_local_input_producer_frame;
    bool netplay_has_last_physical_local_pad;
    std::uint8_t netplay_last_physical_local_pad[kRollbackMaxPadBytes];
    std::size_t netplay_last_physical_local_pad_size;
    bool record_netplay_replays;
    std::uint8_t netplay_last_remote_pad[kRollbackMaxPadBytes];
    bool netplay_has_last_remote_pad;
    bool netplay_has_pace_stall_log_frame;
    std::uint32_t netplay_last_pace_stall_log_frame;
    std::uint32_t netplay_pace_stalls;
    std::uint32_t netplay_pace_stall_streak;
    std::uint32_t netplay_pace_stall_max_streak;
    std::uint32_t netplay_pace_sleep_us;
    bool netplay_timesync_has_sample_frame;
    std::uint32_t netplay_timesync_last_sample_frame;
    bool netplay_timesync_has_recommend_frame;
    std::uint32_t netplay_timesync_last_recommend_frame;
    std::uint32_t netplay_timesync_sample_index;
    std::uint32_t netplay_timesync_sample_count;
    std::uint32_t netplay_timesync_wait_frames;
    std::int32_t netplay_timesync_local[kNetplayTimeSyncWindowFrames];
    std::int32_t netplay_timesync_remote[kNetplayTimeSyncWindowFrames];
    std::ofstream record_file;
    std::string active_replay_path;
    std::vector<RollbackReplayFrame> playback_frames;
    int test_delay_frames;
    std::size_t test_delay_controller;
    RollbackSnapshot* rollback_recovery_snapshot;
    bool rollback_recovery_valid;
    std::uint32_t rollback_recovery_frame;
    RollbackFrameSlot frames[kRollbackInputHistorySize];
    RollbackPendingReplayFrame pending_record_frames[kRollbackPendingRecordHistorySize];
};

RollbackNetplayState sRollbackNetplay;

struct RollbackReplayHeader {
    char magic[8];
    std::uint32_t version;
    std::uint32_t frame_count;
    std::uint32_t controller_count;
    std::uint32_t controller_stride;
    std::uint32_t stage;
    std::uint32_t p1_kind;
    std::uint32_t p2_kind;
    std::uint32_t stocks;
};

constexpr char kRollbackReplayMagic[8] = {'B', 'S', 'R', 'P', 'L', 'Y', '1', '\0'};
constexpr std::uint32_t kRollbackReplayVersion = 14;
constexpr std::uint32_t kRollbackReplayStageDreamLand = 6;
constexpr std::uint32_t kRollbackDefaultP1Character = 9;
constexpr std::uint32_t kRollbackDefaultP2Character = 6;
constexpr std::uint32_t kRollbackStressTestIntervalFrames = 60;
constexpr std::uint32_t kRollbackStressTestWindowFrames = 40;
constexpr std::uint32_t kRollbackDefaultStocks = 2;
constexpr std::uint32_t kRollbackMinCharacter = 1;
constexpr std::uint32_t kRollbackMaxCharacter = 12;
constexpr std::uint32_t kRollbackMinStocks = 1;
constexpr std::uint32_t kRollbackMaxStocks = 99;
constexpr std::uint32_t kRollbackHashMismatchLogLimit = 20;
constexpr std::uint32_t kRollbackPlaybackInputLeadFrames = 0;
constexpr std::uint32_t kRollbackCrashLogPreTargetFrames = 10;
constexpr std::uint32_t kRollbackCrashLogPostTargetFrames = 10;
constexpr std::uint32_t kNetplayMaxPredictionFrames = 8;
constexpr std::uint32_t kNetplayHardPredictionStallFrames = 60;
constexpr std::uint32_t kNetplayClockDriftStallFrames = 45;
constexpr std::uint32_t kNetplayHardClockDriftStallFrames = 90;
constexpr std::uint32_t kNetplayTimeSyncMinFrameAdvantage = 3;
constexpr std::uint32_t kNetplayTimeSyncMaxFrameAdvantage = 9;
constexpr std::uint32_t kNetplayTimeSyncRecommendationIntervalFrames = 240;
constexpr std::uint32_t kNetplayBaseSameFramePaceStalls = 2;
constexpr std::uint32_t kNetplayMaxSameFramePaceStalls = 10;
constexpr std::uint32_t kNetplayBasePaceSleepUs = 1000;
constexpr std::uint32_t kNetplayMaxPaceSleepUs = 4000;
constexpr std::uint32_t kNetplayTimeSyncPaceSleepUs = 16667;
constexpr std::uint32_t kRollbackReplayCommitDelayFrames = kNetplayMaxPredictionFrames;
constexpr bool kNetplayVerboseInputLog = false;

void rollback_reset_pending_record_frames();

void rollback_reset_netplay_timesync()
{
    sRollbackNetplay.netplay_timesync_has_sample_frame = false;
    sRollbackNetplay.netplay_timesync_last_sample_frame = UINT32_MAX;
    sRollbackNetplay.netplay_timesync_has_recommend_frame = false;
    sRollbackNetplay.netplay_timesync_last_recommend_frame = UINT32_MAX;
    sRollbackNetplay.netplay_timesync_sample_index = 0;
    sRollbackNetplay.netplay_timesync_sample_count = 0;
    sRollbackNetplay.netplay_timesync_wait_frames = 0;
    std::memset(sRollbackNetplay.netplay_timesync_local, 0, sizeof(sRollbackNetplay.netplay_timesync_local));
    std::memset(sRollbackNetplay.netplay_timesync_remote, 0, sizeof(sRollbackNetplay.netplay_timesync_remote));
}

std::uint32_t rollback_record_commit_delay_frames()
{
    if (!sRollbackNetplay.netplay_match_active) {
        return kRollbackReplayCommitDelayFrames;
    }

    return std::max(kRollbackReplayCommitDelayFrames,
                    sRollbackNetplay.netplay_frame_delay + kNetplayMaxPredictionFrames + 2u);
}

bool rollback_trace_equal_except_rng(const RollbackStateTrace& expected, const RollbackStateTrace& actual)
{
    RollbackStateTrace expected_without_rng = expected;
    RollbackStateTrace actual_without_rng = actual;
    expected_without_rng.random_seed = 0;
    actual_without_rng.random_seed = 0;
    return std::memcmp(&expected_without_rng, &actual_without_rng, sizeof(expected_without_rng)) == 0;
}
struct RollbackNetplayConfig {
    bool enabled = false;
    int test_delay_frames = 0;
    int test_port = 1;
    int p1_character = static_cast<int>(kRollbackDefaultP1Character);
    int p2_character = static_cast<int>(kRollbackDefaultP2Character);
    int stocks = static_cast<int>(kRollbackDefaultStocks);
    int stress_test_interval = static_cast<int>(kRollbackStressTestIntervalFrames);
    int stress_test_window = static_cast<int>(kRollbackStressTestWindowFrames);
    bool disable_vfx = false;
    bool disable_effect_gobjs = false;
    bool disable_particles = false;
    bool disable_effect_render = false;
    bool log_weapon_info = false;
    bool log_anim_info = false;
    bool log_effect_info = false;
    bool log_item_info = false;
    bool log_particle_info = false;
    bool log_allocator_info = false;
    bool log_sanitize_info = false;
    bool log_camera_info = false;
    bool log_audio_info = false;
    bool log_rng_info = false;
    bool log_state_info = false;
    bool record_netplay_replays = false;
};

std::string rollback_trim(const std::string& value)
{
    const std::size_t begin = value.find_first_not_of(" \t\r\n");

    if (begin == std::string::npos) {
        return {};
    }

    const std::size_t end = value.find_last_not_of(" \t\r\n");

    return value.substr(begin, end - begin + 1);
}

std::string rollback_lower(std::string value)
{
    for (char& ch : value) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return value;
}

bool rollback_parse_bool(const std::string& value, bool default_value)
{
    const std::string lower_value = rollback_lower(rollback_trim(value));

    if (lower_value == "1" || lower_value == "true" || lower_value == "yes" || lower_value == "on") {
        return true;
    }
    if (lower_value == "0" || lower_value == "false" || lower_value == "no" || lower_value == "off") {
        return false;
    }
    return default_value;
}

int rollback_parse_int(const std::string& value, int default_value)
{
    try {
        return std::stoi(rollback_trim(value));
    } catch (...) {
        return default_value;
    }
}

bool rollback_open_config(std::ifstream& config_file, std::string& config_path)
{
#ifdef _WIN32
    char exe_path[MAX_PATH];
    DWORD exe_path_length = GetModuleFileNameA(nullptr, exe_path, static_cast<DWORD>(sizeof(exe_path)));

    if (exe_path_length > 0 && exe_path_length < sizeof(exe_path)) {
        std::string exe_config_path = exe_path;
        const std::size_t slash = exe_config_path.find_last_of("\\/");

        if (slash != std::string::npos) {
            exe_config_path.erase(slash + 1);
            exe_config_path += "config.ini";
            config_file.open(exe_config_path);
            if (config_file.is_open()) {
                config_path = exe_config_path;
                return true;
            }
            config_file.clear();
        }
    }
#endif
#ifndef _WIN32
    const std::filesystem::path config_file_path = rollback_get_exe_directory() / "config.ini";
    config_file.open(config_file_path);
    if (config_file.is_open()) {
        config_path = config_file_path.string();
        return true;
    }
    config_file.clear();
#endif
    return false;
}

std::filesystem::path rollback_get_exe_directory()
{
#ifdef _WIN32
    char exe_path[MAX_PATH];
    DWORD exe_path_length = GetModuleFileNameA(nullptr, exe_path, static_cast<DWORD>(sizeof(exe_path)));

    if (exe_path_length > 0 && exe_path_length < sizeof(exe_path)) {
        return std::filesystem::path(exe_path).parent_path();
    }
#endif
    return std::filesystem::current_path();
}

std::filesystem::path rollback_get_log_path()
{
    return rollback_get_exe_directory() / "rollback.log";
}

std::filesystem::path rollback_get_crash_log_path()
{
    return rollback_get_exe_directory() / "rollback_crash_log.log";
}

void rollback_crash_log_write(bool require_window, const char* message)
{
    if (message == nullptr) {
        return;
    }
    if (require_window && !rollback_crash_log_is_active()) {
        return;
    }

    std::ofstream log_file(rollback_get_crash_log_path(), std::ios::app);
    if (log_file.is_open()) {
        log_file << message;
    }
}

void rollback_log(const char* fmt, ...)
{
#ifdef NDEBUG
    (void)fmt;
#else
    char message[1024];
    va_list args;

    va_start(args, fmt);
    std::vsnprintf(message, sizeof(message), fmt, args);
    va_end(args);

    std::ofstream log_file(rollback_get_log_path(), std::ios::app);
    if (log_file.is_open()) {
        log_file << message;
    }
#endif
}

std::filesystem::path rollback_get_replays_directory()
{
    return rollback_get_exe_directory() / "replays";
}

std::string rollback_make_recording_path(const char* prefix)
{
    std::error_code error;
    std::filesystem::create_directories(rollback_get_replays_directory(), error);

    const auto now = std::chrono::system_clock::now();
    const std::time_t now_time = std::chrono::system_clock::to_time_t(now);
    std::tm local_time{};
#ifdef _WIN32
    localtime_s(&local_time, &now_time);
#else
    localtime_r(&now_time, &local_time);
#endif

    char timestamp[32];
    std::strftime(timestamp, sizeof(timestamp), "%Y%m%d_%H%M%S", &local_time);

    char filename[96];
    std::snprintf(filename, sizeof(filename), "%s_%s.bsr", prefix != nullptr ? prefix : "rollback", timestamp);
    return (rollback_get_replays_directory() / filename).string();
}

RollbackReplayHeader rollback_make_replay_header(std::uint32_t frame_count)
{
    RollbackReplayHeader header{};

    std::memcpy(header.magic, kRollbackReplayMagic, sizeof(header.magic));
    header.version = kRollbackReplayVersion;
    header.frame_count = frame_count;
    header.controller_count = static_cast<std::uint32_t>(kRollbackMaxControllers);
    header.controller_stride = static_cast<std::uint32_t>(kRollbackMaxPadBytes);
    header.stage = kRollbackReplayStageDreamLand;
    header.p1_kind = sRollbackNetplay.p1_character;
    header.p2_kind = sRollbackNetplay.p2_character;
    header.stocks = sRollbackNetplay.stocks;

    return header;
}

void rollback_read_config_file(RollbackNetplayConfig& config)
{
    std::ifstream config_file;
    std::string config_path;

    if (!rollback_open_config(config_file, config_path)) {
        rollback_log("SSB64 rollback: config.ini not found; rollback disabled\n");
        return;
    }

    bool in_rollback_section = false;
    std::string line;

    while (std::getline(config_file, line)) {
        std::string trimmed_line = rollback_trim(line);

        if (trimmed_line.empty() || trimmed_line[0] == '#' || trimmed_line[0] == ';') {
            continue;
        }
        if (trimmed_line.front() == '[' && trimmed_line.back() == ']') {
            std::string section = rollback_lower(rollback_trim(trimmed_line.substr(1, trimmed_line.size() - 2)));
            in_rollback_section = section == "rollback";
            continue;
        }
        if (!in_rollback_section) {
            continue;
        }

        const std::size_t separator = trimmed_line.find('=');

        if (separator == std::string::npos) {
            continue;
        }

        const std::string key = rollback_lower(rollback_trim(trimmed_line.substr(0, separator)));
        const std::string value = rollback_trim(trimmed_line.substr(separator + 1));

        if (key == "enabled") {
            config.enabled = rollback_parse_bool(value, config.enabled);
        } else if (key == "test_delay") {
            config.test_delay_frames = rollback_parse_int(value, config.test_delay_frames);
        } else if (key == "test_port") {
            config.test_port = rollback_parse_int(value, config.test_port);
        } else if (key == "p1_character") {
            config.p1_character = rollback_parse_int(value, config.p1_character);
        } else if (key == "p2_character") {
            config.p2_character = rollback_parse_int(value, config.p2_character);
        } else if (key == "stocks") {
            config.stocks = rollback_parse_int(value, config.stocks);
        } else if (key == "stress_test_interval") {
            config.stress_test_interval = rollback_parse_int(value, config.stress_test_interval);
        } else if (key == "stress_test_window") {
            config.stress_test_window = rollback_parse_int(value, config.stress_test_window);
        } else if (key == "disable_vfx") {
            config.disable_vfx = rollback_parse_bool(value, config.disable_vfx);
        } else if (key == "disable_effect_gobjs") {
            config.disable_effect_gobjs = rollback_parse_bool(value, config.disable_effect_gobjs);
        } else if (key == "disable_particles") {
            config.disable_particles = rollback_parse_bool(value, config.disable_particles);
        } else if (key == "disable_effect_render") {
            config.disable_effect_render = rollback_parse_bool(value, config.disable_effect_render);
        } else if (key == "log_weapon_info" || key == "log_weapons") {
            config.log_weapon_info = rollback_parse_bool(value, config.log_weapon_info);
        } else if (key == "log_anim_info" || key == "log_anims") {
            config.log_anim_info = rollback_parse_bool(value, config.log_anim_info);
        } else if (key == "log_effect_info" || key == "log_effects") {
            config.log_effect_info = rollback_parse_bool(value, config.log_effect_info);
        } else if (key == "log_item_info" || key == "log_items") {
            config.log_item_info = rollback_parse_bool(value, config.log_item_info);
        } else if (key == "log_particle_info" || key == "log_particles") {
            config.log_particle_info = rollback_parse_bool(value, config.log_particle_info);
        } else if (key == "log_allocator_info" || key == "log_allocators") {
            config.log_allocator_info = rollback_parse_bool(value, config.log_allocator_info);
        } else if (key == "log_sanitize_info" || key == "log_sanitize") {
            config.log_sanitize_info = rollback_parse_bool(value, config.log_sanitize_info);
        } else if (key == "log_camera_info" || key == "log_camera") {
            config.log_camera_info = rollback_parse_bool(value, config.log_camera_info);
        } else if (key == "log_audio_info" || key == "log_audio") {
            config.log_audio_info = rollback_parse_bool(value, config.log_audio_info);
        } else if (key == "log_rng_info" || key == "log_rng") {
            config.log_rng_info = rollback_parse_bool(value, config.log_rng_info);
        } else if (key == "log_state_info" || key == "log_rollback_state" || key == "log_extreme_state") {
            config.log_state_info = rollback_parse_bool(value, config.log_state_info);
        } else if (key == "record_netplay_replays" || key == "netplay_record_replays") {
            config.record_netplay_replays = rollback_parse_bool(value, config.record_netplay_replays);
        }
    }

    rollback_log("SSB64 rollback: loaded settings from %s\n", config_path.c_str());
}

void rollback_apply_env_overrides(RollbackNetplayConfig& config)
{
    const char* enabled = std::getenv("SSB64_ROLLBACK_ENABLE");
    const char* test_delay = std::getenv("SSB64_ROLLBACK_TEST_DELAY");
    const char* test_port = std::getenv("SSB64_ROLLBACK_TEST_PORT");
    const char* record_netplay_replays = std::getenv("SSB64_ROLLBACK_RECORD_NETPLAY");

    if (enabled != nullptr && enabled[0] != '\0') {
        config.enabled = rollback_parse_bool(enabled, config.enabled);
    }
    if (test_delay != nullptr && test_delay[0] != '\0') {
        config.test_delay_frames = rollback_parse_int(test_delay, config.test_delay_frames);
    }
    if (test_port != nullptr && test_port[0] != '\0') {
        config.test_port = rollback_parse_int(test_port, config.test_port);
    }
    if (record_netplay_replays != nullptr && record_netplay_replays[0] != '\0') {
        config.record_netplay_replays = rollback_parse_bool(record_netplay_replays, config.record_netplay_replays);
    }
}

RollbackNetplayConfig rollback_load_config()
{
    RollbackNetplayConfig config;

    rollback_read_config_file(config);
    rollback_apply_env_overrides(config);

    config.test_delay_frames = std::max(0, config.test_delay_frames);
    config.test_port = std::max(1, std::min(config.test_port, static_cast<int>(kRollbackMaxControllers)));
    config.p1_character = std::max(static_cast<int>(kRollbackMinCharacter), std::min(config.p1_character, static_cast<int>(kRollbackMaxCharacter)));
    config.p2_character = std::max(static_cast<int>(kRollbackMinCharacter), std::min(config.p2_character, static_cast<int>(kRollbackMaxCharacter)));
    config.stocks = std::max(static_cast<int>(kRollbackMinStocks), std::min(config.stocks, static_cast<int>(kRollbackMaxStocks)));
    config.stress_test_interval = std::max(1, config.stress_test_interval);
    config.stress_test_window = std::max(1, std::min(config.stress_test_window, static_cast<int>(kRollbackInputHistorySize - 1)));

    rollback_log("SSB64 rollback: config enabled=%d test_delay=%d test_port=%d p1_character=%d p2_character=%d stocks=%d stress_interval=%d stress_window=%d disable_vfx=%d disable_effect_gobjs=%d disable_particles=%d disable_effect_render=%d log_weapon=%d log_anim=%d log_effect=%d log_item=%d log_particle=%d log_allocator=%d log_sanitize=%d log_camera=%d log_audio=%d log_rng=%d log_state=%d record_netplay_replays=%d\n",
             config.enabled ? 1 : 0,
             config.test_delay_frames,
             config.test_port,
             config.p1_character,
             config.p2_character,
             config.stocks,
             config.stress_test_interval,
             config.stress_test_window,
             config.disable_vfx ? 1 : 0,
             config.disable_effect_gobjs ? 1 : 0,
             config.disable_particles ? 1 : 0,
             config.disable_effect_render ? 1 : 0,
             config.log_weapon_info ? 1 : 0,
             config.log_anim_info ? 1 : 0,
             config.log_effect_info ? 1 : 0,
             config.log_item_info ? 1 : 0,
             config.log_particle_info ? 1 : 0,
             config.log_allocator_info ? 1 : 0,
             config.log_sanitize_info ? 1 : 0,
             config.log_camera_info ? 1 : 0,
             config.log_audio_info ? 1 : 0,
             config.log_rng_info ? 1 : 0,
             config.log_state_info ? 1 : 0,
             config.record_netplay_replays ? 1 : 0);

    return config;
}

std::uint32_t rollback_slot_index(std::uint32_t frame)
{
    return frame % kRollbackInputHistorySize;
}

std::uint32_t rollback_pending_record_slot_index(std::uint32_t frame)
{
    return frame % kRollbackPendingRecordHistorySize;
}

RollbackFrameSlot& rollback_slot_for_frame(std::uint32_t frame)
{
    return sRollbackNetplay.frames[rollback_slot_index(frame)];
}

std::uint32_t rollback_hash_pad_bytes(const void* pad, std::size_t pad_size)
{
    const auto* bytes = static_cast<const std::uint8_t*>(pad);
    std::uint32_t hash = 2166136261u;
    for (std::size_t index = 0; index < pad_size; index++) {
        hash ^= bytes[index];
        hash *= 16777619u;
    }
    return hash;
}

std::uint32_t rollback_pad_head_bytes(const void* pad, std::size_t pad_size)
{
    std::uint32_t head = 0;
    std::memcpy(&head, pad, std::min<std::size_t>(pad_size, sizeof(head)));
    return head;
}

bool rollback_netplay_should_log_resim_input(std::uint32_t frame)
{
    return sRollbackNetplay.netplay_match_active &&
           (frame <= 30 ||
            sRollbackNetplay.rollback_simulation_active ||
            (sRollbackNetplay.netplay_debug_input_log_start <= sRollbackNetplay.netplay_debug_input_log_end &&
             frame >= sRollbackNetplay.netplay_debug_input_log_start &&
             frame <= sRollbackNetplay.netplay_debug_input_log_end));
}

bool rollback_slot_matches_frame(const RollbackFrameSlot& slot, std::uint32_t frame)
{
    return slot.has_input && slot.input.frame == frame;
}

bool rollback_recover_target_snapshot(std::uint32_t target_frame, const char* reason)
{
    if (sRollbackNetplay.rollback_recovery_snapshot != nullptr &&
        sRollbackNetplay.rollback_recovery_valid &&
        sRollbackNetplay.rollback_recovery_frame == target_frame) {
        const bool recovered = rollback_load_state(sRollbackNetplay.rollback_recovery_snapshot);
        rollback_log("SSB64 rollback resim: recover current target reason=%s frame=%u ok=%d\n",
                     reason,
                     target_frame,
                     recovered ? 1 : 0);
        return recovered;
    }

    RollbackFrameSlot& target_slot = rollback_slot_for_frame(target_frame);
    if (rollback_slot_matches_frame(target_slot, target_frame) &&
        target_slot.has_snapshot &&
        target_slot.snapshot != nullptr) {
        const bool recovered = rollback_load_state(target_slot.snapshot);
        rollback_log("SSB64 rollback resim: recover ring target reason=%s frame=%u ok=%d\n",
                     reason,
                     target_frame,
                     recovered ? 1 : 0);
        return recovered;
    }

    rollback_log("SSB64 rollback resim: no target snapshot reason=%s frame=%u\n",
                 reason,
                 target_frame);
    return false;
}

void rollback_clear_frame_slots()
{
    for (RollbackFrameSlot& frame_slot : sRollbackNetplay.frames) {
        frame_slot.has_input = false;
        frame_slot.has_snapshot = false;
        std::memset(&frame_slot.input, 0, sizeof(frame_slot.input));
        std::memset(&frame_slot.game_input, 0, sizeof(frame_slot.game_input));
    }
    sRollbackNetplay.saved_snapshots = 0;
    sRollbackNetplay.failed_saves = 0;
    sRollbackNetplay.delayed_input_logs = 0;
    sRollbackNetplay.last_recorded_frame = UINT32_MAX;
    rollback_reset_pending_record_frames();
    sRollbackNetplay.playback_hash_mismatches = 0;
    sRollbackNetplay.playback_rng_only_mismatches = 0;
    sRollbackNetplay.playback_hash_matches = 0;
}

std::uint64_t rollback_hash_bytes(const void* data, std::size_t size)
{
    constexpr std::uint64_t offset = 14695981039346656037ull;
    constexpr std::uint64_t prime = 1099511628211ull;
    const auto* bytes = static_cast<const unsigned char*>(data);
    std::uint64_t hash = offset;

    for (std::size_t index = 0; index < size; index++) {
        hash ^= bytes[index];
        hash *= prime;
    }
    return hash;
}

std::uint64_t rollback_hash_input_frame(const RollbackInputFrame& input)
{
    return rollback_hash_bytes(&input, sizeof(input));
}

void rollback_reset_pending_record_frames()
{
    std::memset(sRollbackNetplay.pending_record_frames, 0, sizeof(sRollbackNetplay.pending_record_frames));
    sRollbackNetplay.last_pending_record_frame = UINT32_MAX;
    sRollbackNetplay.next_record_commit_frame = 0;
    sRollbackNetplay.next_hash_commit_frame = 0;
}

bool rollback_get_pending_record_frame(std::uint32_t frame, const RollbackPendingReplayFrame** out_pending_frame)
{
    if (out_pending_frame == nullptr) {
        return false;
    }

    const RollbackPendingReplayFrame& pending_frame =
        sRollbackNetplay.pending_record_frames[rollback_pending_record_slot_index(frame)];
    if (!pending_frame.valid || pending_frame.frame != frame) {
        return false;
    }

    *out_pending_frame = &pending_frame;
    return true;
}

void rollback_store_pending_record_frame(std::uint32_t frame,
                                         const RollbackInputFrame& input,
                                         const RollbackStateHashParts& hash,
                                         const RollbackStateTrace& trace,
                                         bool has_predicted_netplay_input)
{
    RollbackPendingReplayFrame& pending_frame =
        sRollbackNetplay.pending_record_frames[rollback_pending_record_slot_index(frame)];

    pending_frame.valid = true;
    pending_frame.has_predicted_netplay_input = has_predicted_netplay_input;
    pending_frame.frame = frame;
    pending_frame.replay_frame.input = input;
    pending_frame.replay_frame.hash = hash;
    pending_frame.replay_frame.trace = trace;

    if (sRollbackNetplay.last_pending_record_frame == UINT32_MAX ||
        frame > sRollbackNetplay.last_pending_record_frame) {
        sRollbackNetplay.last_pending_record_frame = frame;
    }
}

bool rollback_write_replay_frame_data(const RollbackReplayFrame& replay_frame)
{
    if (!sRollbackNetplay.record_file.is_open()) {
        return false;
    }

    if (!sRollbackNetplay.record_header_written) {
        RollbackReplayHeader header = rollback_make_replay_header(0);
        sRollbackNetplay.record_file.write(reinterpret_cast<const char*>(&header), sizeof(header));
        sRollbackNetplay.record_header_written = true;
    }

    sRollbackNetplay.record_file.write(reinterpret_cast<const char*>(&replay_frame), sizeof(replay_frame));
    sRollbackNetplay.record_file.flush();
    return sRollbackNetplay.record_file.good();
}

bool rollback_pending_frame_is_confirmed(const RollbackPendingReplayFrame& pending_frame)
{
    if (!pending_frame.has_predicted_netplay_input) {
        return true;
    }

    if (!sRollbackNetplay.netplay_match_active) {
        return false;
    }

    const std::uint32_t remote_player_index =
        (sRollbackNetplay.netplay_local_player_index == 0) ? 1u : 0u;
    if ((pending_frame.replay_frame.input.valid_mask & (1u << remote_player_index)) == 0) {
        return false;
    }

    if (pending_frame.frame < sRollbackNetplay.netplay_frame_delay) {
        std::uint8_t zero_pad[kRollbackMaxPadBytes]{};
        return std::memcmp(zero_pad,
                           pending_frame.replay_frame.input.pads[remote_player_index],
                           kRollbackMaxPadBytes) == 0;
    }

    std::uint8_t actual_pad[kRollbackMaxPadBytes]{};
    if (!ssb64::NetplayGetRemotePad(pending_frame.frame,
                                    remote_player_index,
                                    actual_pad,
                                    kRollbackMaxPadBytes)) {
        return false;
    }

    return std::memcmp(actual_pad,
                       pending_frame.replay_frame.input.pads[remote_player_index],
                       kRollbackMaxPadBytes) == 0;
}

void rollback_commit_recording_frames(std::uint32_t commit_through_frame, bool require_confirmed = true)
{
    if (!sRollbackNetplay.recording_active || sRollbackNetplay.next_record_commit_frame == UINT32_MAX) {
        return;
    }

    std::uint32_t forced_unconfirmed_logs = 0;
    while (sRollbackNetplay.next_record_commit_frame <= commit_through_frame) {
        const RollbackPendingReplayFrame* pending_frame = nullptr;
        if (!rollback_get_pending_record_frame(sRollbackNetplay.next_record_commit_frame, &pending_frame)) {
            return;
        }

        if (!rollback_pending_frame_is_confirmed(*pending_frame)) {
            if (require_confirmed) {
                return;
            }
            if (forced_unconfirmed_logs < 8) {
                rollback_log("SSB64 rollback replay: force-writing unconfirmed frame %u on close\n",
                             sRollbackNetplay.next_record_commit_frame);
                forced_unconfirmed_logs++;
            }
        }

        if (rollback_write_replay_frame_data(pending_frame->replay_frame)) {
            sRollbackNetplay.last_recorded_frame = sRollbackNetplay.next_record_commit_frame;
        } else {
            rollback_log("SSB64 rollback replay: failed to write frame %u\n",
                         sRollbackNetplay.next_record_commit_frame);
            return;
        }

        sRollbackNetplay.next_record_commit_frame++;
    }
}

void rollback_commit_netplay_hashes(std::uint32_t commit_through_frame)
{
    if (!sRollbackNetplay.netplay_match_active || sRollbackNetplay.next_hash_commit_frame == UINT32_MAX) {
        return;
    }

    while (sRollbackNetplay.next_hash_commit_frame <= commit_through_frame) {
        const RollbackPendingReplayFrame* pending_frame = nullptr;
        if (!rollback_get_pending_record_frame(sRollbackNetplay.next_hash_commit_frame, &pending_frame) ||
            !rollback_pending_frame_is_confirmed(*pending_frame)) {
            return;
        }

        const bool audit_hash_frame =
            sRollbackNetplay.next_hash_commit_frame <= sRollbackNetplay.netplay_hash_audit_until;
        if (audit_hash_frame ||
            sRollbackNetplay.next_hash_commit_frame == 0 ||
            (sRollbackNetplay.next_hash_commit_frame % 60) == 0) {
            const RollbackStateHashParts& hash = pending_frame->replay_frame.hash;
            ssb64::NetplaySubmitStateHash(sRollbackNetplay.next_hash_commit_frame,
                                          hash.state,
                                          hash.battle,
                                          hash.fighters[0],
                                          hash.fighters[1]);
        }

        sRollbackNetplay.next_hash_commit_frame++;
    }
}

void rollback_close_recording()
{
    if (!sRollbackNetplay.record_file.is_open()) {
        return;
    }

    if (sRollbackNetplay.last_pending_record_frame != UINT32_MAX) {
        rollback_commit_recording_frames(sRollbackNetplay.last_pending_record_frame, false);
    }

    RollbackReplayHeader header = rollback_make_replay_header(sRollbackNetplay.last_recorded_frame == UINT32_MAX ? 0 : sRollbackNetplay.last_recorded_frame + 1);
    sRollbackNetplay.record_file.seekp(0, std::ios::beg);
    sRollbackNetplay.record_file.write(reinterpret_cast<const char*>(&header), sizeof(header));
    sRollbackNetplay.record_file.close();

    rollback_log("SSB64 rollback replay: saved %u frames to %s\n",
                 header.frame_count,
                 sRollbackNetplay.active_replay_path.c_str());
}

void rollback_reset_session_modes()
{
    rollback_close_recording();
    sRollbackNetplay.recording_active = false;
    sRollbackNetplay.playback_active = false;
    sRollbackNetplay.record_header_written = false;
    sRollbackNetplay.playback_hash_mismatches = 0;
    sRollbackNetplay.playback_rng_only_mismatches = 0;
    sRollbackNetplay.playback_hash_matches = 0;
    sRollbackNetplay.rollback_simulation_active = false;
    sRollbackNetplay.rollback_simulation_passes = 0;
    sRollbackNetplay.rollback_simulation_failures = 0;
    sRollbackNetplay.stress_test_enabled = false;
    sRollbackNetplay.stress_test_next_target = sRollbackNetplay.stress_test_interval;
    sRollbackNetplay.crash_log_window_enabled = false;
    sRollbackNetplay.crash_log_start = 0;
    sRollbackNetplay.crash_log_end = 0;
    sRollbackNetplay.netplay_match_active = false;
    sRollbackNetplay.netplay_local_player_index = 0;
    sRollbackNetplay.netplay_frame_delay = 0;
    sRollbackNetplay.netplay_hash_audit_until = 0;
    sRollbackNetplay.netplay_has_last_remote_pad = false;
    sRollbackNetplay.netplay_has_local_input_submit_frame = false;
    sRollbackNetplay.netplay_last_local_input_submit_frame = UINT32_MAX;
    sRollbackNetplay.netplay_has_local_input_producer_frame = false;
    sRollbackNetplay.netplay_next_local_input_producer_frame = 0;
    sRollbackNetplay.netplay_has_last_physical_local_pad = false;
    sRollbackNetplay.netplay_last_physical_local_pad_size = 0;
    sRollbackNetplay.netplay_has_pace_stall_log_frame = false;
    sRollbackNetplay.netplay_last_pace_stall_log_frame = UINT32_MAX;
    sRollbackNetplay.netplay_pace_stalls = 0;
    sRollbackNetplay.netplay_pace_stall_streak = 0;
    sRollbackNetplay.netplay_pace_stall_max_streak = 0;
    sRollbackNetplay.netplay_pace_sleep_us = kNetplayBasePaceSleepUs;
    rollback_reset_netplay_timesync();
    std::memset(sRollbackNetplay.netplay_last_remote_pad, 0, sizeof(sRollbackNetplay.netplay_last_remote_pad));
    std::memset(sRollbackNetplay.netplay_last_physical_local_pad, 0, sizeof(sRollbackNetplay.netplay_last_physical_local_pad));
    sRollbackNetplay.playback_frames.clear();
    sRollbackNetplay.active_replay_path.clear();
    sRollbackNetplay.last_recorded_frame = UINT32_MAX;
    rollback_reset_pending_record_frames();
    sRollbackNetplay.rollback_recovery_valid = false;
    sRollbackNetplay.rollback_recovery_frame = 0;
}

bool rollback_begin_recording_file(const char* prefix)
{
    rollback_close_recording();

    sRollbackNetplay.active_replay_path = rollback_make_recording_path(prefix);
    sRollbackNetplay.record_file.open(sRollbackNetplay.active_replay_path, std::ios::binary | std::ios::trunc);

    if (!sRollbackNetplay.record_file.is_open()) {
        rollback_log("SSB64 rollback replay: failed to create %s\n", sRollbackNetplay.active_replay_path.c_str());
        sRollbackNetplay.active_replay_path.clear();
        return false;
    }

    sRollbackNetplay.recording_active = true;
    sRollbackNetplay.playback_active = false;
    sRollbackNetplay.record_header_written = false;
    sRollbackNetplay.last_recorded_frame = UINT32_MAX;
    rollback_reset_pending_record_frames();
    return true;
}

bool rollback_load_replay_file(const char* replay_path)
{
    if (replay_path == nullptr || replay_path[0] == '\0') {
        rollback_log("SSB64 rollback replay: no replay path selected\n");
        return false;
    }

    std::ifstream replay_file(replay_path, std::ios::binary);
    if (!replay_file.is_open()) {
        rollback_log("SSB64 rollback replay: failed to open %s\n", replay_path);
        return false;
    }

    RollbackReplayHeader header{};
    replay_file.read(reinterpret_cast<char*>(&header), sizeof(header));

    if (!replay_file.good() || std::memcmp(header.magic, kRollbackReplayMagic, sizeof(header.magic)) != 0) {
        rollback_log("SSB64 rollback replay: invalid replay file %s\n", replay_path);
        return false;
    }

    if (header.version != kRollbackReplayVersion) {
        rollback_log("SSB64 rollback replay: incompatible replay version %u in %s; expected %u. Record a fresh replay.\n",
                     header.version,
                     replay_path,
                     kRollbackReplayVersion);
        return false;
    }

    if (header.controller_count > kRollbackMaxControllers || header.controller_stride > kRollbackMaxPadBytes) {
        rollback_log("SSB64 rollback replay: invalid controller metadata in %s\n", replay_path);
        return false;
    }

    if (header.p1_kind < kRollbackMinCharacter || header.p1_kind > kRollbackMaxCharacter ||
        header.p2_kind < kRollbackMinCharacter || header.p2_kind > kRollbackMaxCharacter ||
        header.stocks < kRollbackMinStocks || header.stocks > kRollbackMaxStocks) {
        rollback_log("SSB64 rollback replay: invalid match metadata in %s\n", replay_path);
        return false;
    }

    sRollbackNetplay.playback_frames.assign(header.frame_count, {});
    if (header.frame_count > 0) {
        replay_file.read(reinterpret_cast<char*>(sRollbackNetplay.playback_frames.data()),
                         static_cast<std::streamsize>(sizeof(RollbackReplayFrame) * sRollbackNetplay.playback_frames.size()));
    }

    if (!replay_file.good() && !replay_file.eof()) {
        rollback_log("SSB64 rollback replay: failed while reading %s\n", replay_path);
        sRollbackNetplay.playback_frames.clear();
        return false;
    }

    sRollbackNetplay.active_replay_path = replay_path;
    sRollbackNetplay.p1_character = header.p1_kind;
    sRollbackNetplay.p2_character = header.p2_kind;
    sRollbackNetplay.stocks = header.stocks;
    rollback_log("SSB64 rollback replay: loaded %u frames from %s p1_character=%u p2_character=%u stocks=%u\n",
                 header.frame_count,
                 replay_path,
                 header.p1_kind,
                 header.p2_kind,
                 header.stocks);
    return true;
}

bool rollback_begin_simulation(std::uint32_t target_frame,
                               std::uint32_t rollback_window,
                               bool resume_after_start_snapshot = false)
{
    rollback_window = std::max<std::uint32_t>(1, std::min<std::uint32_t>(rollback_window, kRollbackInputHistorySize - 1));

    if (target_frame <= rollback_window) {
        rollback_log("SSB64 rollback resim: target frame %u is too early for window %u\n",
                     target_frame,
                     rollback_window);
        ssb64::NetplayDebugLog("RF reason=early t=%u w=%u\n", target_frame, rollback_window);
        sRollbackNetplay.rollback_simulation_failures++;
        return false;
    }

    const std::uint32_t start_frame = target_frame - rollback_window;
    RollbackFrameSlot& start_slot = rollback_slot_for_frame(start_frame);

    if (!rollback_slot_matches_frame(start_slot, start_frame) || !start_slot.has_snapshot || start_slot.snapshot == nullptr) {
        rollback_log("SSB64 rollback resim: missing snapshot for start=%u target=%u window=%u\n",
                     start_frame,
                     target_frame,
                     rollback_window);
        ssb64::NetplayDebugLog("RF reason=nosnap s=%u t=%u w=%u\n", start_frame, target_frame, rollback_window);
        sRollbackNetplay.rollback_simulation_failures++;
        return false;
    }

    sRollbackNetplay.rollback_recovery_valid =
        (sRollbackNetplay.rollback_recovery_snapshot != nullptr &&
         rollback_save_state(target_frame, sRollbackNetplay.rollback_recovery_snapshot));
    sRollbackNetplay.rollback_recovery_frame = target_frame;
    rollback_log("SSB64 rollback resim: captured recovery target frame=%u ok=%d\n",
                 target_frame,
                 sRollbackNetplay.rollback_recovery_valid ? 1 : 0);

    if (!rollback_load_state(start_slot.snapshot)) {
        rollback_log("SSB64 rollback resim: failed to load snapshot start=%u target=%u\n",
                     start_frame,
                     target_frame);
        ssb64::NetplayDebugLog("RF reason=load s=%u t=%u w=%u\n", start_frame, target_frame, rollback_window);
        rollback_recover_target_snapshot(target_frame, "load-start-fail");
        sRollbackNetplay.rollback_simulation_failures++;
        return false;
    }

    if (sRollbackNetplay.netplay_match_active) {
        RollbackStateHashParts loaded_hash{};
        if (rollback_hash_state_parts(start_frame, &loaded_hash)) {
            ROLLBACK_DEBUG_LOG(RollbackNetplayLogger::ResimStartHash(start_frame, target_frame, loaded_hash));
        }
    }

    bool loaded_snapshot_matches_replay = true;
    if (sRollbackNetplay.playback_active && start_frame < sRollbackNetplay.playback_frames.size()) {
        RollbackStateHashParts loaded_hash{};
        RollbackStateTrace loaded_trace{};
        if (rollback_hash_state_parts(start_frame, &loaded_hash) &&
            rollback_trace_state(start_frame, &loaded_trace)) {
            const RollbackReplayFrame& expected_start_frame = sRollbackNetplay.playback_frames[start_frame];
            loaded_snapshot_matches_replay = (loaded_hash.state == expected_start_frame.hash.state);
            rollback_log("SSB64 rollback resim: loaded snapshot check frame=%u expected=0x%016llx actual=0x%016llx battle_expected=0x%016llx battle_actual=0x%016llx counts_expected f/i/w=%u/%u/%u counts_actual f/i/w=%u/%u/%u seed_expected=%d seed_actual=%d i0_expected=0x%016llx i0_actual=0x%016llx w0_expected=0x%016llx w0_actual=0x%016llx match=%d\n",
                         start_frame,
                         static_cast<unsigned long long>(expected_start_frame.hash.state),
                         static_cast<unsigned long long>(loaded_hash.state),
                         static_cast<unsigned long long>(expected_start_frame.hash.battle),
                         static_cast<unsigned long long>(loaded_hash.battle),
                         expected_start_frame.hash.fighter_count,
                         expected_start_frame.hash.item_count,
                         expected_start_frame.hash.weapon_count,
                         loaded_hash.fighter_count,
                         loaded_hash.item_count,
                         loaded_hash.weapon_count,
                         expected_start_frame.trace.random_seed,
                         loaded_trace.random_seed,
                         static_cast<unsigned long long>(expected_start_frame.hash.items[0]),
                         static_cast<unsigned long long>(loaded_hash.items[0]),
                         static_cast<unsigned long long>(expected_start_frame.hash.weapons[0]),
                         static_cast<unsigned long long>(loaded_hash.weapons[0]),
                         loaded_snapshot_matches_replay ? 1 : 0);
            ROLLBACK_DEBUG_LOG(RollbackNetplayLogger::TraceDiff(expected_start_frame.trace, loaded_trace));
        }
    }

    if (!loaded_snapshot_matches_replay) {
        rollback_log("SSB64 rollback resim: aborting bad start snapshot start=%u target=%u; refusing to simulate corrupted rollback state\n",
                     start_frame,
                     target_frame);
        ssb64::NetplayDebugLog("RF reason=badstart s=%u t=%u w=%u\n", start_frame, target_frame, rollback_window);
        rollback_recover_target_snapshot(target_frame, "bad-start");
        sRollbackNetplay.rollback_simulation_failures++;
        return false;
    }

    sRollbackNetplay.rollback_simulation_active = true;
    sRollbackNetplay.rollback_simulation_start = start_frame;
    sRollbackNetplay.rollback_simulation_target = target_frame;
    const std::uint32_t resume_frame = resume_after_start_snapshot ? (start_frame + 1) : start_frame;
    sRollbackNetplay.battle_frame = resume_frame;

    rollback_log("SSB64 rollback resim: rewound from frame %u to snapshot %u; replaying from frame %u (%u frames)\n",
                 target_frame,
                 start_frame,
                 resume_frame,
                 (target_frame >= resume_frame) ? (target_frame - resume_frame + 1) : 0);
    ROLLBACK_DEBUG_LOG(RollbackNetplayLogger::ResimBegin(start_frame, target_frame, rollback_window, resume_frame, sRollbackNetplay.crash_log_start, sRollbackNetplay.crash_log_end));
    return true;
}

void rollback_allocate_frame_snapshots()
{
    for (RollbackFrameSlot& frame_slot : sRollbackNetplay.frames) {
        if (frame_slot.snapshot == nullptr) {
            frame_slot.snapshot = rollback_create_snapshot();
            if (frame_slot.snapshot == nullptr) {
                sRollbackNetplay.allocation_failed = true;
            }
        }
    }
}

void rollback_destroy_frame_snapshots()
{
    for (RollbackFrameSlot& frame_slot : sRollbackNetplay.frames) {
        rollback_destroy_snapshot(frame_slot.snapshot);
        frame_slot.snapshot = nullptr;
    }
}

void rollback_log_battle_transition()
{
    if (sRollbackNetplay.battle_active == sRollbackNetplay.was_battle_active) {
        return;
    }

    if (sRollbackNetplay.battle_active) {
        sRollbackNetplay.battle_frame = 0;
        sRollbackNetplay.battle_rng_seeded = false;
        port_diag_reset_rollback_rng();
        port_diag_reset_rollback_stage();
        rollback_clear_frame_slots();
        rollback_log("SSB64 rollback: VS battle input capture active at host frame %u; test_delay=%d test_port=%zu\n",
                 sRollbackNetplay.host_frame,
                 sRollbackNetplay.test_delay_frames,
                 sRollbackNetplay.test_delay_controller + 1);
    } else {
        rollback_close_recording();
        if (sRollbackNetplay.playback_active) {
            rollback_log("SSB64 rollback replay: playback ended; hash_matches=%u hash_mismatches=%u rng_only=%u resim_passes=%u resim_failures=%u\n",
                         sRollbackNetplay.playback_hash_matches,
                         sRollbackNetplay.playback_hash_mismatches,
                         sRollbackNetplay.playback_rng_only_mismatches,
                         sRollbackNetplay.rollback_simulation_passes,
                         sRollbackNetplay.rollback_simulation_failures);
        }
        rollback_log("SSB64 rollback: VS battle input capture inactive at host frame %u\n", sRollbackNetplay.host_frame);
    }
    sRollbackNetplay.was_battle_active = sRollbackNetplay.battle_active;
}

} // namespace

void rollback_log_external(const char* fmt, ...)
{
#ifdef NDEBUG
    (void)fmt;
#else
    char message[1024];
    va_list args;

    va_start(args, fmt);
    std::vsnprintf(message, sizeof(message), fmt, args);
    va_end(args);

    std::ofstream log_file(rollback_get_log_path(), std::ios::app);
    if (log_file.is_open()) {
        log_file << message;
    }
    rollback_crash_log_write(true, message);
#endif
}

extern "C" void rollback_crash_log_external(const char* fmt, ...)
{
#ifdef NDEBUG
    (void)fmt;
#else
    char message[2048];
    va_list args;

    va_start(args, fmt);
    std::vsnprintf(message, sizeof(message), fmt, args);
    va_end(args);

    rollback_crash_log_write(false, message);
#endif
}

extern "C" int rollback_crash_log_is_active(void)
{
#ifdef NDEBUG
    return 0;
#else
    if (!sRollbackNetplay.crash_log_window_enabled || !sRollbackNetplay.battle_active) {
        return 0;
    }
    if (sRollbackNetplay.rollback_simulation_active) {
        const std::uint32_t resim_log_end = sRollbackNetplay.rollback_simulation_target + 10;

        return (sRollbackNetplay.battle_frame >= sRollbackNetplay.rollback_simulation_start &&
                sRollbackNetplay.battle_frame <= resim_log_end) ? 1 : 0;
    }
    return (sRollbackNetplay.battle_frame >= sRollbackNetplay.crash_log_start &&
            sRollbackNetplay.battle_frame <= sRollbackNetplay.crash_log_end) ? 1 : 0;
#endif
}

static int rollback_crash_log_category_enabled(bool enabled)
{
    return (enabled && rollback_crash_log_is_active() != 0) ? 1 : 0;
}

extern "C" int rollback_crash_log_weapon_info_enabled(void)
{
    return rollback_crash_log_category_enabled(sRollbackNetplay.log_weapon_info);
}

extern "C" int rollback_crash_log_anim_info_enabled(void)
{
    return rollback_crash_log_category_enabled(sRollbackNetplay.log_anim_info);
}

extern "C" int rollback_crash_log_effect_info_enabled(void)
{
    return rollback_crash_log_category_enabled(sRollbackNetplay.log_effect_info);
}

extern "C" int rollback_crash_log_item_info_enabled(void)
{
    return rollback_crash_log_category_enabled(sRollbackNetplay.log_item_info);
}

extern "C" int rollback_crash_log_particle_info_enabled(void)
{
    return rollback_crash_log_category_enabled(sRollbackNetplay.log_particle_info);
}

extern "C" int rollback_crash_log_allocator_info_enabled(void)
{
    return rollback_crash_log_category_enabled(sRollbackNetplay.log_allocator_info);
}

extern "C" int rollback_crash_log_sanitize_info_enabled(void)
{
    return rollback_crash_log_category_enabled(sRollbackNetplay.log_sanitize_info);
}

extern "C" int rollback_crash_log_camera_info_enabled(void)
{
    return rollback_crash_log_category_enabled(sRollbackNetplay.log_camera_info);
}

extern "C" int rollback_crash_log_audio_info_enabled(void)
{
    return rollback_crash_log_category_enabled(sRollbackNetplay.log_audio_info);
}

extern "C" int rollback_crash_log_rng_info_enabled(void)
{
    return rollback_crash_log_category_enabled(sRollbackNetplay.log_rng_info);
}

extern "C" int rollback_crash_log_state_info_enabled(void)
{
    return rollback_crash_log_category_enabled(sRollbackNetplay.log_state_info);
}

extern "C" std::uint32_t rollback_netplay_get_battle_frame(void)
{
    return sRollbackNetplay.battle_frame;
}

extern "C" std::uint32_t rollback_netplay_get_host_frame(void)
{
    return sRollbackNetplay.host_frame;
}

extern "C" RollbackNetplayStats rollback_netplay_get_stats(void)
{
    return {
        sRollbackNetplay.rollback_simulation_passes,
        sRollbackNetplay.rollback_simulation_failures,
        sRollbackNetplay.playback_hash_mismatches,
        sRollbackNetplay.netplay_pace_stalls,
        sRollbackNetplay.netplay_pace_stall_streak,
        sRollbackNetplay.netplay_pace_stall_max_streak,
    };
}

void rollback_netplay_init()
{
    sRollbackNetplay.enabled = false;
    sRollbackNetplay.battle_active = false;
    sRollbackNetplay.was_battle_active = false;
    sRollbackNetplay.battle_rng_seeded = false;
    sRollbackNetplay.allocation_failed = false;
    sRollbackNetplay.host_frame = 0;
    sRollbackNetplay.battle_frame = 0;
    sRollbackNetplay.saved_snapshots = 0;
    sRollbackNetplay.failed_saves = 0;
    sRollbackNetplay.delayed_input_logs = 0;
    sRollbackNetplay.test_delay_frames = 0;
    sRollbackNetplay.test_delay_controller = 0;
    sRollbackNetplay.rollback_simulation_active = false;
    sRollbackNetplay.rollback_simulation_start = 0;
    sRollbackNetplay.rollback_simulation_target = 0;
    sRollbackNetplay.rollback_simulation_passes = 0;
    sRollbackNetplay.rollback_simulation_failures = 0;
    sRollbackNetplay.stress_test_enabled = false;
    sRollbackNetplay.stress_test_next_target = kRollbackStressTestIntervalFrames;
    sRollbackNetplay.stress_test_interval = kRollbackStressTestIntervalFrames;
    sRollbackNetplay.stress_test_window = kRollbackStressTestWindowFrames;
    sRollbackNetplay.crash_log_window_enabled = false;
    sRollbackNetplay.crash_log_start = 0;
    sRollbackNetplay.crash_log_end = 0;
    sRollbackNetplay.disable_vfx = false;
    sRollbackNetplay.disable_effect_gobjs = false;
    sRollbackNetplay.disable_particles = false;
    sRollbackNetplay.disable_effect_render = false;
    sRollbackNetplay.log_weapon_info = false;
    sRollbackNetplay.log_anim_info = false;
    sRollbackNetplay.log_effect_info = false;
    sRollbackNetplay.log_item_info = false;
    sRollbackNetplay.log_particle_info = false;
    sRollbackNetplay.log_allocator_info = false;
    sRollbackNetplay.log_sanitize_info = false;
    sRollbackNetplay.log_camera_info = false;
    sRollbackNetplay.log_audio_info = false;
    sRollbackNetplay.log_rng_info = false;
    sRollbackNetplay.log_state_info = false;
    sRollbackNetplay.p1_character = kRollbackDefaultP1Character;
    sRollbackNetplay.p2_character = kRollbackDefaultP2Character;
    sRollbackNetplay.stocks = kRollbackDefaultStocks;
    sRollbackNetplay.netplay_match_active = false;
    sRollbackNetplay.netplay_local_player_index = 0;
    sRollbackNetplay.netplay_frame_delay = 0;
    sRollbackNetplay.record_netplay_replays = false;
    sRollbackNetplay.netplay_has_last_remote_pad = false;
    sRollbackNetplay.netplay_has_local_input_submit_frame = false;
    sRollbackNetplay.netplay_last_local_input_submit_frame = UINT32_MAX;
    sRollbackNetplay.netplay_has_local_input_producer_frame = false;
    sRollbackNetplay.netplay_next_local_input_producer_frame = 0;
    sRollbackNetplay.netplay_has_last_physical_local_pad = false;
    sRollbackNetplay.netplay_last_physical_local_pad_size = 0;
    sRollbackNetplay.netplay_pace_stalls = 0;
    sRollbackNetplay.netplay_pace_stall_streak = 0;
    sRollbackNetplay.netplay_pace_stall_max_streak = 0;
    sRollbackNetplay.netplay_pace_sleep_us = kNetplayBasePaceSleepUs;
    rollback_reset_netplay_timesync();
    std::memset(sRollbackNetplay.netplay_last_remote_pad, 0, sizeof(sRollbackNetplay.netplay_last_remote_pad));
    std::memset(sRollbackNetplay.netplay_last_physical_local_pad, 0, sizeof(sRollbackNetplay.netplay_last_physical_local_pad));
    sRollbackNetplay.last_recorded_frame = UINT32_MAX;
    rollback_reset_pending_record_frames();
    sRollbackNetplay.recording_active = false;
    sRollbackNetplay.playback_active = false;
    sRollbackNetplay.record_header_written = false;
    sRollbackNetplay.playback_hash_mismatches = 0;
    sRollbackNetplay.playback_rng_only_mismatches = 0;
    sRollbackNetplay.playback_hash_matches = 0;
    sRollbackNetplay.rollback_recovery_snapshot = rollback_create_snapshot();
    sRollbackNetplay.rollback_recovery_valid = false;
    sRollbackNetplay.rollback_recovery_frame = 0;
    if (sRollbackNetplay.rollback_recovery_snapshot == nullptr) {
        sRollbackNetplay.allocation_failed = true;
    }
    rollback_allocate_frame_snapshots();
    RollbackNetplayConfig config = rollback_load_config();

    sRollbackNetplay.enabled = config.enabled;
    sRollbackNetplay.test_delay_frames = config.test_delay_frames;
    sRollbackNetplay.test_delay_controller = static_cast<std::size_t>(config.test_port - 1);
    sRollbackNetplay.p1_character = static_cast<std::uint32_t>(config.p1_character);
    sRollbackNetplay.p2_character = static_cast<std::uint32_t>(config.p2_character);
    sRollbackNetplay.stocks = static_cast<std::uint32_t>(config.stocks);
    sRollbackNetplay.stress_test_interval = static_cast<std::uint32_t>(config.stress_test_interval);
    sRollbackNetplay.stress_test_window = static_cast<std::uint32_t>(config.stress_test_window);
    sRollbackNetplay.stress_test_next_target = sRollbackNetplay.stress_test_interval;
    sRollbackNetplay.disable_vfx = config.disable_vfx;
    sRollbackNetplay.disable_effect_gobjs = config.disable_effect_gobjs;
    sRollbackNetplay.disable_particles = config.disable_particles;
    sRollbackNetplay.disable_effect_render = config.disable_effect_render;
    sRollbackNetplay.log_weapon_info = config.log_weapon_info;
    sRollbackNetplay.log_anim_info = config.log_anim_info;
    sRollbackNetplay.log_effect_info = config.log_effect_info;
    sRollbackNetplay.log_item_info = config.log_item_info;
    sRollbackNetplay.log_particle_info = config.log_particle_info;
    sRollbackNetplay.log_allocator_info = config.log_allocator_info;
    sRollbackNetplay.log_sanitize_info = config.log_sanitize_info;
    sRollbackNetplay.log_camera_info = config.log_camera_info;
    sRollbackNetplay.log_audio_info = config.log_audio_info;
    sRollbackNetplay.log_rng_info = config.log_rng_info;
    sRollbackNetplay.log_state_info = config.log_state_info;
    sRollbackNetplay.record_netplay_replays = config.record_netplay_replays;
    sRollbackNetplay.crash_log_window_enabled = false;
    sRollbackNetplay.crash_log_start = 0;
    sRollbackNetplay.crash_log_end = 0;

    {
        std::ofstream crash_log(rollback_get_crash_log_path(), std::ios::trunc);
        if (crash_log.is_open()) {
            crash_log << "INIT stress_interval=" << sRollbackNetplay.stress_test_interval
                      << " stress_window=" << sRollbackNetplay.stress_test_window
                      << " w=" << sRollbackNetplay.crash_log_start
                      << ".." << sRollbackNetplay.crash_log_end
                      << " en=" << (sRollbackNetplay.crash_log_window_enabled ? 1 : 0)
                      << "\n";
        }
    }

    if (sRollbackNetplay.enabled) {
        rollback_log("SSB64 rollback: local rollback session enabled; snapshot bytes=%zu history=%zu\n",
                 rollback_get_snapshot_size(),
                 kRollbackInputHistorySize);
        if (sRollbackNetplay.test_delay_frames > 0) {
            rollback_log("SSB64 rollback: local delay test active; port=%zu delay=%d frames\n",
                     sRollbackNetplay.test_delay_controller + 1,
                     sRollbackNetplay.test_delay_frames);
        }
    }
    if (sRollbackNetplay.allocation_failed) {
        rollback_log("SSB64 rollback: failed to allocate one or more rollback snapshots\n");
    }
}

void rollback_netplay_shutdown()
{
    rollback_reset_session_modes();
    rollback_destroy_frame_snapshots();
    rollback_destroy_snapshot(sRollbackNetplay.rollback_recovery_snapshot);
    sRollbackNetplay.rollback_recovery_snapshot = nullptr;
    sRollbackNetplay.rollback_recovery_valid = false;
    sRollbackNetplay.enabled = false;
    sRollbackNetplay.battle_active = false;
    sRollbackNetplay.was_battle_active = false;
    sRollbackNetplay.battle_rng_seeded = false;
    ssb64::NetplayStopSession();
}

void rollback_netplay_set_enabled(bool enabled)
{
    sRollbackNetplay.enabled = enabled;
}

bool rollback_netplay_is_enabled()
{
    return sRollbackNetplay.enabled;
}

bool rollback_netplay_is_battle_active()
{
    return sRollbackNetplay.enabled && port_diag_is_vs_battle_playable() != 0;
}

void rollback_netplay_set_record_netplay_replays(bool enabled)
{
    sRollbackNetplay.record_netplay_replays = enabled;
    rollback_log("SSB64 rollback replay: netplay recording %s\n", enabled ? "enabled" : "disabled");
}

bool rollback_netplay_get_record_netplay_replays()
{
    return sRollbackNetplay.record_netplay_replays;
}

void rollback_netplay_poll_synced_match_start()
{
    ssb64::NetplayStartInfo start{};
    if (!ssb64::NetplayConsumeStart(&start)) {
        return;
    }

    if (!rollback_netplay_start_synced_match(start.p1_character,
                                             start.p2_character,
                                             start.stocks,
                                             start.frame_delay,
                                             start.local_player_index)) {
        ssb64::NetplayStopSession();
    }
}

void rollback_netplay_begin_frame(std::uint32_t host_frame)
{
    rollback_netplay_poll_synced_match_start();

    sRollbackNetplay.host_frame = host_frame;
    sRollbackNetplay.battle_active = rollback_netplay_is_battle_active();
    rollback_log_battle_transition();

    if (!sRollbackNetplay.battle_active) {
        return;
    }

    if (!sRollbackNetplay.rollback_simulation_active &&
        !sRollbackNetplay.battle_rng_seeded &&
        sRollbackNetplay.battle_frame == 0) {
        port_diag_reset_rollback_rng();
        sRollbackNetplay.battle_rng_seeded = true;
        rollback_log("SSB64 rollback: reset gameplay RNG seed at first battle frame host=%u\n",
                     sRollbackNetplay.host_frame);
    }

    RollbackFrameSlot& frame_slot = rollback_slot_for_frame(sRollbackNetplay.battle_frame);
    RollbackInputFrame& input_frame = frame_slot.input;
    RollbackInputFrame& game_input_frame = frame_slot.game_input;

    std::memset(&input_frame, 0, sizeof(input_frame));
    std::memset(&frame_slot.game_input, 0, sizeof(frame_slot.game_input));
    input_frame.frame = sRollbackNetplay.battle_frame;
    frame_slot.game_input.frame = sRollbackNetplay.battle_frame;
    frame_slot.has_input = true;
    frame_slot.has_predicted_netplay_input = false;
    if (!sRollbackNetplay.rollback_simulation_active) {
        frame_slot.has_snapshot = false;
    }

}

std::int32_t rollback_netplay_estimate_local_frame_advantage(std::uint32_t latest_remote_input_frame)
{
    std::uint32_t ping_ms = 0;
    const std::uint32_t ping_frames = ssb64::NetplayGetLastPingMs(&ping_ms)
        ? ((ping_ms * 60u) + 500u) / 1000u
        : 0u;
    const std::uint32_t estimated_remote_frame = latest_remote_input_frame + ping_frames;
    return static_cast<std::int32_t>(estimated_remote_frame) -
           static_cast<std::int32_t>(sRollbackNetplay.battle_frame);
}

void rollback_netplay_timesync_sample(std::int32_t local_frame_advantage,
                                      std::int32_t remote_frame_advantage)
{
    if (sRollbackNetplay.netplay_timesync_has_sample_frame &&
        sRollbackNetplay.netplay_timesync_last_sample_frame == sRollbackNetplay.battle_frame) {
        return;
    }

    const std::uint32_t sample_index =
        sRollbackNetplay.netplay_timesync_sample_index % kNetplayTimeSyncWindowFrames;
    sRollbackNetplay.netplay_timesync_local[sample_index] = local_frame_advantage;
    sRollbackNetplay.netplay_timesync_remote[sample_index] = remote_frame_advantage;
    sRollbackNetplay.netplay_timesync_sample_index =
        (sample_index + 1) % kNetplayTimeSyncWindowFrames;
    sRollbackNetplay.netplay_timesync_sample_count =
        std::min<std::uint32_t>(sRollbackNetplay.netplay_timesync_sample_count + 1,
                                kNetplayTimeSyncWindowFrames);
    sRollbackNetplay.netplay_timesync_has_sample_frame = true;
    sRollbackNetplay.netplay_timesync_last_sample_frame = sRollbackNetplay.battle_frame;
}

std::uint32_t rollback_netplay_timesync_recommend_wait()
{
    if (sRollbackNetplay.netplay_timesync_sample_count < kNetplayTimeSyncWindowFrames) {
        return 0;
    }

    std::int32_t local_sum = 0;
    std::int32_t remote_sum = 0;
    for (std::uint32_t index = 0; index < kNetplayTimeSyncWindowFrames; index++) {
        local_sum += sRollbackNetplay.netplay_timesync_local[index];
        remote_sum += sRollbackNetplay.netplay_timesync_remote[index];
    }

    const float local_average =
        static_cast<float>(local_sum) / static_cast<float>(kNetplayTimeSyncWindowFrames);
    const float remote_average =
        static_cast<float>(remote_sum) / static_cast<float>(kNetplayTimeSyncWindowFrames);
    if (local_average >= remote_average) {
        return 0;
    }

    const std::uint32_t sleep_frames =
        static_cast<std::uint32_t>(((remote_average - local_average) / 2.0f) + 0.5f);
    if (sleep_frames < kNetplayTimeSyncMinFrameAdvantage) {
        return 0;
    }

    return std::min<std::uint32_t>(sleep_frames, kNetplayTimeSyncMaxFrameAdvantage);
}

bool rollback_netplay_should_stall_frame()
{
    if (!sRollbackNetplay.battle_active ||
        !sRollbackNetplay.netplay_match_active ||
        sRollbackNetplay.rollback_simulation_active ||
        !ssb64::NetplayIsMatchActive()) {
        sRollbackNetplay.netplay_pace_stall_streak = 0;
        sRollbackNetplay.netplay_pace_sleep_us = kNetplayBasePaceSleepUs;
        return false;
    }

    const std::uint32_t local_player_index = sRollbackNetplay.netplay_local_player_index;
    const std::uint32_t remote_player_index = (local_player_index == 0) ? 1u : 0u;
    std::uint32_t latest_remote_input_frame = 0;
    const bool has_remote_input =
        ssb64::NetplayGetLatestRemoteFrame(remote_player_index, &latest_remote_input_frame);
    std::uint32_t remote_clock_frame = 0;
    const bool has_remote_clock =
        ssb64::NetplayGetRemoteClockFrame(remote_player_index, &remote_clock_frame);

    const std::uint32_t prediction_debt =
        (has_remote_input && sRollbackNetplay.battle_frame > latest_remote_input_frame)
            ? (sRollbackNetplay.battle_frame - latest_remote_input_frame)
            : 0;
    const std::uint32_t clock_delta =
        (has_remote_clock && sRollbackNetplay.battle_frame > remote_clock_frame)
            ? (sRollbackNetplay.battle_frame - remote_clock_frame)
            : 0;

    const bool input_debt_stall =
        has_remote_input && prediction_debt > kNetplayMaxPredictionFrames;
    const bool missing_input_stall =
        !has_remote_input &&
        sRollbackNetplay.battle_frame >
            (sRollbackNetplay.netplay_frame_delay + kNetplayMaxPredictionFrames);
    const bool clock_drift_stall =
        has_remote_clock && clock_delta > kNetplayClockDriftStallFrames;
    const bool hard_stall =
        (has_remote_input && prediction_debt > kNetplayHardPredictionStallFrames) ||
        (has_remote_clock && clock_delta > kNetplayHardClockDriftStallFrames);

    const std::uint32_t prediction_overage =
        (has_remote_input && prediction_debt > kNetplayMaxPredictionFrames)
            ? (prediction_debt - kNetplayMaxPredictionFrames)
            : 0;
    const std::uint32_t clock_overage =
        (has_remote_clock && clock_delta > kNetplayClockDriftStallFrames)
            ? (clock_delta - kNetplayClockDriftStallFrames)
            : 0;
    const std::uint32_t pace_overage = std::max(prediction_overage, clock_overage);
    const std::uint32_t same_frame_stall_budget =
        std::min(kNetplayMaxSameFramePaceStalls,
                 kNetplayBaseSameFramePaceStalls + (pace_overage / 16));
    const std::uint32_t pace_sleep_us =
        std::min(kNetplayMaxPaceSleepUs,
                 kNetplayBasePaceSleepUs + (pace_overage * 100));
    sRollbackNetplay.netplay_pace_sleep_us = pace_sleep_us;

    const char* stall_reason = nullptr;
    if (input_debt_stall) {
        stall_reason = "input_debt";
    } else if (missing_input_stall) {
        stall_reason = "no_remote_input";
    } else if (clock_drift_stall) {
        stall_reason = "clock_drift";
    } else {
        sRollbackNetplay.netplay_pace_stall_streak = 0;
        sRollbackNetplay.netplay_pace_sleep_us = kNetplayBasePaceSleepUs;
        return false;
    }

    if (hard_stall) {
        sRollbackNetplay.netplay_pace_stalls++;
        sRollbackNetplay.netplay_pace_stall_streak++;
        sRollbackNetplay.netplay_pace_stall_max_streak =
            std::max(sRollbackNetplay.netplay_pace_stall_max_streak,
                     sRollbackNetplay.netplay_pace_stall_streak);
        if (!sRollbackNetplay.netplay_has_pace_stall_log_frame ||
            sRollbackNetplay.netplay_last_pace_stall_log_frame != sRollbackNetplay.battle_frame) {
            ssb64::NetplayDebugLog("W f=%u rp=%u reason=%s action=hard_stall lri=%s%u pd=%u pcap=%u hpcap=%u rc=%s%u cd=%u ccap=%u hccap=%u delay=%u st=%u streak=%u sleep=%u over=%u max=%u\n",
                                   sRollbackNetplay.battle_frame,
                                   remote_player_index,
                                   stall_reason,
                                   has_remote_input ? "" : "none/",
                                   has_remote_input ? latest_remote_input_frame : 0,
                                   prediction_debt,
                                   kNetplayMaxPredictionFrames,
                                   kNetplayHardPredictionStallFrames,
                                   has_remote_clock ? "" : "none/",
                                   has_remote_clock ? remote_clock_frame : 0,
                                   clock_delta,
                                   kNetplayClockDriftStallFrames,
                                   kNetplayHardClockDriftStallFrames,
                                   sRollbackNetplay.netplay_frame_delay,
                                   sRollbackNetplay.netplay_pace_stalls,
                                   sRollbackNetplay.netplay_pace_stall_streak,
                                   pace_sleep_us,
                                   pace_overage,
                                   sRollbackNetplay.netplay_pace_stall_max_streak);
            sRollbackNetplay.netplay_has_pace_stall_log_frame = true;
            sRollbackNetplay.netplay_last_pace_stall_log_frame = sRollbackNetplay.battle_frame;
        }
        return true;
    }

    if (!sRollbackNetplay.netplay_has_pace_stall_log_frame ||
        sRollbackNetplay.netplay_last_pace_stall_log_frame != sRollbackNetplay.battle_frame) {
        sRollbackNetplay.netplay_pace_stall_streak = 0;
    }
    if (sRollbackNetplay.netplay_pace_stall_streak >= same_frame_stall_budget) {
        ssb64::NetplayDebugLog("W f=%u rp=%u reason=%s action=advance lri=%s%u pd=%u pcap=%u rc=%s%u cd=%u ccap=%u delay=%u st=%u streak=%u budget=%u sleep=%u over=%u max=%u\n",
                               sRollbackNetplay.battle_frame,
                               remote_player_index,
                               stall_reason,
                               has_remote_input ? "" : "none/",
                               has_remote_input ? latest_remote_input_frame : 0,
                               prediction_debt,
                               kNetplayMaxPredictionFrames,
                               has_remote_clock ? "" : "none/",
                               has_remote_clock ? remote_clock_frame : 0,
                               clock_delta,
                               kNetplayClockDriftStallFrames,
                               sRollbackNetplay.netplay_frame_delay,
                               sRollbackNetplay.netplay_pace_stalls,
                               sRollbackNetplay.netplay_pace_stall_streak,
                               same_frame_stall_budget,
                               pace_sleep_us,
                               pace_overage,
                               sRollbackNetplay.netplay_pace_stall_max_streak);
        sRollbackNetplay.netplay_pace_stall_streak = 0;
        return false;
    }

    sRollbackNetplay.netplay_pace_stalls++;
    sRollbackNetplay.netplay_pace_stall_streak++;
    sRollbackNetplay.netplay_pace_stall_max_streak =
        std::max(sRollbackNetplay.netplay_pace_stall_max_streak,
                 sRollbackNetplay.netplay_pace_stall_streak);
    if (!sRollbackNetplay.netplay_has_pace_stall_log_frame ||
        sRollbackNetplay.netplay_last_pace_stall_log_frame != sRollbackNetplay.battle_frame) {
        ssb64::NetplayDebugLog("W f=%u rp=%u reason=%s action=stall lri=%s%u pd=%u pcap=%u rc=%s%u cd=%u ccap=%u delay=%u st=%u streak=%u budget=%u sleep=%u over=%u max=%u\n",
                               sRollbackNetplay.battle_frame,
                               remote_player_index,
                               stall_reason,
                               has_remote_input ? "" : "none/",
                               has_remote_input ? latest_remote_input_frame : 0,
                               prediction_debt,
                               kNetplayMaxPredictionFrames,
                               has_remote_clock ? "" : "none/",
                               has_remote_clock ? remote_clock_frame : 0,
                               clock_delta,
                               kNetplayClockDriftStallFrames,
                               sRollbackNetplay.netplay_frame_delay,
                               sRollbackNetplay.netplay_pace_stalls,
                               sRollbackNetplay.netplay_pace_stall_streak,
                               same_frame_stall_budget,
                               pace_sleep_us,
                               pace_overage,
                               sRollbackNetplay.netplay_pace_stall_max_streak);
        sRollbackNetplay.netplay_has_pace_stall_log_frame = true;
        sRollbackNetplay.netplay_last_pace_stall_log_frame = sRollbackNetplay.battle_frame;
    }

    return true;
}

std::uint32_t rollback_netplay_get_pace_sleep_us()
{
    return std::max(kNetplayBasePaceSleepUs,
                    std::min(sRollbackNetplay.netplay_pace_sleep_us, kNetplayMaxPaceSleepUs));
}

std::uint32_t rollback_netplay_consume_timesync_sleep_us()
{
    if (!sRollbackNetplay.battle_active ||
        !sRollbackNetplay.netplay_match_active ||
        sRollbackNetplay.rollback_simulation_active ||
        !ssb64::NetplayIsMatchActive() ||
        sRollbackNetplay.netplay_timesync_sample_count < kNetplayTimeSyncWindowFrames) {
        return 0;
    }

    if (sRollbackNetplay.netplay_timesync_has_recommend_frame &&
        sRollbackNetplay.battle_frame <= sRollbackNetplay.netplay_timesync_last_recommend_frame) {
        return 0;
    }

    const std::uint32_t wait_frames = rollback_netplay_timesync_recommend_wait();
    sRollbackNetplay.netplay_timesync_has_recommend_frame = true;
    sRollbackNetplay.netplay_timesync_last_recommend_frame =
        sRollbackNetplay.battle_frame + kNetplayTimeSyncRecommendationIntervalFrames;

    if (wait_frames == 0) {
        return 0;
    }

    const std::uint32_t sleep_us = wait_frames * kNetplayTimeSyncPaceSleepUs;
    ssb64::NetplayDebugLog("T f=%u action=sleep frames=%u sleep=%u next=%u\n",
                           sRollbackNetplay.battle_frame,
                           wait_frames,
                           sleep_us,
                           sRollbackNetplay.netplay_timesync_last_recommend_frame);
    return sleep_us;
}

void rollback_netplay_submit_physical_local_input(const void* pad, std::size_t pad_size)
{
    if (pad == nullptr ||
        pad_size == 0 ||
        !sRollbackNetplay.battle_active ||
        !sRollbackNetplay.netplay_match_active ||
        sRollbackNetplay.playback_active ||
        !ssb64::NetplayIsMatchActive()) {
        return;
    }

    const std::size_t copy_size = std::min<std::size_t>(pad_size, kRollbackMaxPadBytes);
    const std::uint32_t local_player_index = sRollbackNetplay.netplay_local_player_index;

    if (!sRollbackNetplay.netplay_has_local_input_producer_frame) {
        sRollbackNetplay.netplay_next_local_input_producer_frame = sRollbackNetplay.battle_frame;
        sRollbackNetplay.netplay_has_local_input_producer_frame = true;
    }

    if (sRollbackNetplay.netplay_next_local_input_producer_frame < sRollbackNetplay.battle_frame) {
        sRollbackNetplay.netplay_next_local_input_producer_frame = sRollbackNetplay.battle_frame;
    }

    if (sRollbackNetplay.rollback_simulation_active &&
        sRollbackNetplay.netplay_next_local_input_producer_frame <= sRollbackNetplay.rollback_simulation_target) {
        sRollbackNetplay.netplay_next_local_input_producer_frame =
            sRollbackNetplay.rollback_simulation_target + 1;
    }

    const std::uint32_t producer_frame = sRollbackNetplay.netplay_next_local_input_producer_frame;
    const std::uint32_t execution_frame = producer_frame + sRollbackNetplay.netplay_frame_delay;

    if (kNetplayVerboseInputLog) {
        ssb64::NetplayDebugLog("Q f=%u pf=%u hf=%u ef=%u d=%u p=%u h=%08x b=%08x r=%u\n",
                               sRollbackNetplay.battle_frame,
                               producer_frame,
                               sRollbackNetplay.host_frame,
                               execution_frame,
                               sRollbackNetplay.netplay_frame_delay,
                               local_player_index,
                               rollback_hash_pad_bytes(pad, copy_size),
                               rollback_pad_head_bytes(pad, copy_size),
                               sRollbackNetplay.rollback_simulation_active ? 1 : 0);
    }

    ssb64::NetplaySubmitLocalPad(execution_frame,
                                 local_player_index,
                                 pad,
                                 copy_size,
                                 producer_frame);
    std::uint32_t latest_remote_input_frame = 0;
    const std::uint32_t remote_player_index = (local_player_index == 0) ? 1u : 0u;
    if (ssb64::NetplayGetLatestRemoteFrame(remote_player_index, &latest_remote_input_frame)) {
        std::int32_t remote_frame_advantage = 0;
        const bool has_remote_frame_advantage =
            ssb64::NetplayGetRemoteFrameAdvantage(remote_player_index, &remote_frame_advantage);
        rollback_netplay_timesync_sample(
            rollback_netplay_estimate_local_frame_advantage(latest_remote_input_frame),
            has_remote_frame_advantage ? remote_frame_advantage : 0);
    }
    sRollbackNetplay.netplay_has_local_input_submit_frame = true;
    sRollbackNetplay.netplay_last_local_input_submit_frame = producer_frame;
    sRollbackNetplay.netplay_next_local_input_producer_frame = producer_frame + 1;
}

void rollback_netplay_submit_last_local_input()
{
    if (!sRollbackNetplay.netplay_has_last_physical_local_pad) {
        return;
    }

    rollback_netplay_submit_physical_local_input(sRollbackNetplay.netplay_last_physical_local_pad,
                                                sRollbackNetplay.netplay_last_physical_local_pad_size);
}

void rollback_netplay_resend_local_input()
{
    if (!sRollbackNetplay.battle_active ||
        !sRollbackNetplay.netplay_match_active ||
        sRollbackNetplay.playback_active ||
        !ssb64::NetplayIsMatchActive()) {
        return;
    }

    ssb64::NetplayResendLocalPads(sRollbackNetplay.netplay_local_player_index,
                                  sRollbackNetplay.battle_frame);
}

void rollback_netplay_capture_pads(void* pads, std::size_t pad_count, std::size_t pad_stride)
{
    if (!sRollbackNetplay.battle_active || pads == nullptr || pad_stride == 0) {
        return;
    }

    RollbackFrameSlot& frame_slot = rollback_slot_for_frame(sRollbackNetplay.battle_frame);
    RollbackInputFrame& input_frame = frame_slot.input;
    RollbackInputFrame& game_input_frame = frame_slot.game_input;
    const std::size_t controller_count = std::min(pad_count, kRollbackMaxControllers);
    const std::size_t copy_size = std::min(pad_stride, kRollbackMaxPadBytes);
    auto* pad_bytes = static_cast<std::uint8_t*>(pads);
    const bool network_match = sRollbackNetplay.netplay_match_active && ssb64::NetplayIsMatchActive();
    const std::uint32_t local_player_index = sRollbackNetplay.netplay_local_player_index;
    const std::uint32_t remote_player_index = (local_player_index == 0) ? 1u : 0u;
    const std::uint32_t physical_local_input_index = 0;
    std::uint8_t physical_local_pad[kRollbackMaxPadBytes]{};
    char input_sources[kRollbackMaxControllers] = {'N', 'N', 'N', 'N'};
    if (network_match &&
        !sRollbackNetplay.rollback_simulation_active &&
        controller_count > physical_local_input_index) {
        std::memcpy(physical_local_pad, pad_bytes + (physical_local_input_index * pad_stride), copy_size);
        std::memcpy(sRollbackNetplay.netplay_last_physical_local_pad, physical_local_pad, copy_size);
        sRollbackNetplay.netplay_last_physical_local_pad_size = copy_size;
        sRollbackNetplay.netplay_has_last_physical_local_pad = true;
    }
    if (network_match && kNetplayVerboseInputLog && controller_count > 0) {
        std::uint32_t slot_hashes[kRollbackMaxControllers]{};
        std::uint32_t slot_heads[kRollbackMaxControllers]{};
        for (std::size_t slot_index = 0; slot_index < controller_count; slot_index++) {
            const std::uint8_t* slot_pad = pad_bytes + (slot_index * pad_stride);
            slot_hashes[slot_index] = rollback_hash_pad_bytes(slot_pad, copy_size);
            slot_heads[slot_index] = rollback_pad_head_bytes(slot_pad, copy_size);
        }
        ssb64::NetplayDebugLog("C f=%u lp=%u rp=%u c=%zu h=%08x,%08x,%08x,%08x b=%08x,%08x,%08x,%08x\n",
                               sRollbackNetplay.battle_frame,
                               local_player_index,
                               remote_player_index,
                               controller_count,
                               slot_hashes[0],
                               slot_hashes[1],
                               slot_hashes[2],
                               slot_hashes[3],
                               slot_heads[0],
                               slot_heads[1],
                               slot_heads[2],
                               slot_heads[3]);
    }

    input_frame.pad_count = static_cast<std::uint32_t>(controller_count);
    game_input_frame.frame = sRollbackNetplay.battle_frame;
    game_input_frame.pad_count = static_cast<std::uint32_t>(controller_count);

    if (sRollbackNetplay.playback_active) {
        const std::uint32_t playback_input_frame = sRollbackNetplay.battle_frame + kRollbackPlaybackInputLeadFrames;

        if (playback_input_frame >= sRollbackNetplay.playback_frames.size()) {
            std::memset(pads, 0, pad_stride * controller_count);
            if (sRollbackNetplay.delayed_input_logs < 10) {
                rollback_log("SSB64 rollback replay: playback reached end at frame %u input_frame=%u\n",
                             sRollbackNetplay.battle_frame,
                             playback_input_frame);
                sRollbackNetplay.delayed_input_logs++;
            }
            return;
        }

        const RollbackReplayFrame& replay_frame = sRollbackNetplay.playback_frames[playback_input_frame];
        if (replay_frame.input.frame != playback_input_frame && sRollbackNetplay.delayed_input_logs < 10) {
            rollback_log("SSB64 rollback replay: input frame mismatch playback_frame=%u input_frame=%u replay_frame=%u\n",
                         sRollbackNetplay.battle_frame,
                         playback_input_frame,
                         replay_frame.input.frame);
            sRollbackNetplay.delayed_input_logs++;
        }
        input_frame = replay_frame.input;
        game_input_frame = replay_frame.input;

        for (std::size_t controller_index = 0; controller_index < controller_count; controller_index++) {
            std::uint8_t* pad = pad_bytes + (controller_index * pad_stride);
            std::memcpy(pad, replay_frame.input.pads[controller_index], copy_size);
        }
        return;
    }

    if (network_match &&
        !sRollbackNetplay.rollback_simulation_active &&
        controller_count > local_player_index) {
        rollback_netplay_submit_physical_local_input(physical_local_pad, copy_size);
    }

    for (std::size_t controller_index = 0; controller_index < controller_count; controller_index++) {
        std::uint8_t* pad = pad_bytes + (controller_index * pad_stride);
        const std::uint8_t* output_pad = input_frame.pads[controller_index];

        std::memcpy(input_frame.pads[controller_index], pad, copy_size);
        input_frame.valid_mask |= (1u << controller_index);

        if (network_match && controller_index == local_player_index) {
            if (ssb64::NetplayGetLocalPad(sRollbackNetplay.battle_frame,
                                           static_cast<std::uint32_t>(controller_index),
                                           input_frame.pads[controller_index],
                                           copy_size)) {
                input_sources[controller_index] = 'L';
            } else {
                std::memset(input_frame.pads[controller_index], 0, copy_size);
                input_sources[controller_index] = 'Z';
            }
            output_pad = input_frame.pads[controller_index];
            if (kNetplayVerboseInputLog) {
                ssb64::NetplayDebugLog("A f=%u p=%zu src=%c h=%08x b=%08x\n",
                                       sRollbackNetplay.battle_frame,
                                       controller_index,
                                       input_sources[controller_index],
                                       rollback_hash_pad_bytes(output_pad, copy_size),
                                       rollback_pad_head_bytes(output_pad, copy_size));
            }
        }

        if (network_match && controller_index == remote_player_index) {
            if (ssb64::NetplayGetRemotePad(sRollbackNetplay.battle_frame,
                                           remote_player_index,
                                           input_frame.pads[controller_index],
                                           copy_size)) {
                std::memcpy(sRollbackNetplay.netplay_last_remote_pad,
                            input_frame.pads[controller_index],
                            copy_size);
                sRollbackNetplay.netplay_has_last_remote_pad = true;
                if (kNetplayVerboseInputLog) {
                    ssb64::NetplayDebugLog("A f=%u p=%zu src=rem h=%08x b=%08x\n",
                                           sRollbackNetplay.battle_frame,
                                           controller_index,
                                           rollback_hash_pad_bytes(input_frame.pads[controller_index], copy_size),
                                           rollback_pad_head_bytes(input_frame.pads[controller_index], copy_size));
                }
                input_sources[controller_index] = 'R';
            } else if (sRollbackNetplay.netplay_has_last_remote_pad) {
                std::memcpy(input_frame.pads[controller_index],
                            sRollbackNetplay.netplay_last_remote_pad,
                            copy_size);
                ssb64::NetplayMarkPredictedPad(sRollbackNetplay.battle_frame,
                                                remote_player_index,
                                                input_frame.pads[controller_index],
                                                copy_size);
                frame_slot.has_predicted_netplay_input = true;
                input_sources[controller_index] = 'P';
                if (kNetplayVerboseInputLog) {
                    ssb64::NetplayDebugLog("A f=%u p=%zu src=last h=%08x b=%08x\n",
                                           sRollbackNetplay.battle_frame,
                                           controller_index,
                                           rollback_hash_pad_bytes(input_frame.pads[controller_index], copy_size),
                                           rollback_pad_head_bytes(input_frame.pads[controller_index], copy_size));
                }
            } else {
                std::memset(input_frame.pads[controller_index], 0, copy_size);
                ssb64::NetplayMarkPredictedPad(sRollbackNetplay.battle_frame,
                                                remote_player_index,
                                                input_frame.pads[controller_index],
                                                copy_size);
                frame_slot.has_predicted_netplay_input = true;
                input_sources[controller_index] = 'Z';
                if (kNetplayVerboseInputLog) {
                    ssb64::NetplayDebugLog("A f=%u p=%zu src=zero h=%08x b=%08x\n",
                                           sRollbackNetplay.battle_frame,
                                           controller_index,
                                           rollback_hash_pad_bytes(input_frame.pads[controller_index], copy_size),
                                           rollback_pad_head_bytes(input_frame.pads[controller_index], copy_size));
                }
            }
            output_pad = input_frame.pads[controller_index];
        }

        if (!network_match &&
            sRollbackNetplay.test_delay_frames > 0 &&
            controller_index == sRollbackNetplay.test_delay_controller &&
            sRollbackNetplay.battle_frame >= static_cast<std::uint32_t>(sRollbackNetplay.test_delay_frames)) {
            const std::uint32_t delayed_frame =
                sRollbackNetplay.battle_frame - static_cast<std::uint32_t>(sRollbackNetplay.test_delay_frames);
            const RollbackFrameSlot& delayed_slot = rollback_slot_for_frame(delayed_frame);

            if (rollback_slot_matches_frame(delayed_slot, delayed_frame) &&
                (delayed_slot.input.valid_mask & (1u << controller_index)) != 0) {
                output_pad = delayed_slot.input.pads[controller_index];
                if (sRollbackNetplay.delayed_input_logs < 10) {
                    rollback_log("SSB64 rollback: delayed port %zu frame %u using frame %u\n",
                             controller_index + 1,
                             sRollbackNetplay.battle_frame,
                             delayed_frame);
                    sRollbackNetplay.delayed_input_logs++;
                }
            }
        }

        std::memcpy(pad, output_pad, copy_size);
        std::memcpy(game_input_frame.pads[controller_index], output_pad, copy_size);
        game_input_frame.valid_mask |= (1u << controller_index);
    }

    if (network_match && rollback_netplay_should_log_resim_input(sRollbackNetplay.battle_frame)) {
        const std::uint32_t p0_hash = controller_count > 0 ? rollback_hash_pad_bytes(game_input_frame.pads[0], copy_size) : 0;
        const std::uint32_t p1_hash = controller_count > 1 ? rollback_hash_pad_bytes(game_input_frame.pads[1], copy_size) : 0;
        const std::uint32_t p0_head = controller_count > 0 ? rollback_pad_head_bytes(game_input_frame.pads[0], copy_size) : 0;
        const std::uint32_t p1_head = controller_count > 1 ? rollback_pad_head_bytes(game_input_frame.pads[1], copy_size) : 0;
        ROLLBACK_DEBUG_LOG(RollbackNetplayLogger::NetplayInput(sRollbackNetplay.battle_frame,
                                                        sRollbackNetplay.rollback_simulation_active,
                                                        input_sources[0],
                                                        p0_hash,
                                                        p0_head,
                                                        input_sources[1],
                                                        p1_hash,
                                                        p1_head));
    }

}

extern "C" void rollback_netplay_capture_game_pads(void* pads, std::size_t pad_count, std::size_t pad_stride)
{
    rollback_netplay_capture_pads(pads, pad_count, pad_stride);
}

extern "C" void rollback_netplay_capture_game_controllers(void* controllers, std::size_t controller_count, std::size_t controller_stride)
{
    rollback_netplay_capture_pads(controllers, controller_count, controller_stride);
}

bool rollback_netplay_start_recording_session()
{
    rollback_reset_session_modes();

    if (!rollback_begin_recording_file("rollback")) {
        return false;
    }

    sRollbackNetplay.enabled = true;

    rollback_log("SSB64 rollback replay: recording session starting, output=%s\n",
                 sRollbackNetplay.active_replay_path.c_str());

    if (port_diag_start_rollback_vs_battle(static_cast<int>(sRollbackNetplay.p1_character),
                                           static_cast<int>(sRollbackNetplay.p2_character),
                                           static_cast<int>(sRollbackNetplay.stocks)) == 0) {
        rollback_log("SSB64 rollback replay: failed to request VS battle scene\n");
        rollback_reset_session_modes();
        return false;
    }
    return true;
}

bool rollback_netplay_load_recording_session(const char* replay_path)
{
    rollback_reset_session_modes();

    if (!rollback_load_replay_file(replay_path)) {
        return false;
    }

    sRollbackNetplay.enabled = true;
    sRollbackNetplay.recording_active = false;
    sRollbackNetplay.playback_active = true;
    sRollbackNetplay.delayed_input_logs = 0;

    rollback_log("SSB64 rollback replay: playback session starting, input=%s\n", replay_path);

    if (port_diag_start_rollback_vs_battle(static_cast<int>(sRollbackNetplay.p1_character),
                                           static_cast<int>(sRollbackNetplay.p2_character),
                                           static_cast<int>(sRollbackNetplay.stocks)) == 0) {
        rollback_log("SSB64 rollback replay: failed to request VS battle scene\n");
        rollback_reset_session_modes();
        return false;
    }
    return true;
}

bool rollback_netplay_load_stress_test_session(const char* replay_path)
{
    if (!rollback_netplay_load_recording_session(replay_path)) {
        return false;
    }

    sRollbackNetplay.stress_test_enabled = true;
    sRollbackNetplay.stress_test_next_target = sRollbackNetplay.stress_test_interval;
    sRollbackNetplay.crash_log_window_enabled = true;
    sRollbackNetplay.crash_log_start = 0;
    sRollbackNetplay.crash_log_end = UINT32_MAX;

    rollback_log("SSB64 rollback stress: playback stress test active; interval=%u window=%u input=%s\n",
                 sRollbackNetplay.stress_test_interval,
                 sRollbackNetplay.stress_test_window,
                 replay_path);
    return true;
}

bool rollback_netplay_start_synced_match(std::uint32_t p1_character,
                                         std::uint32_t p2_character,
                                         std::uint32_t stocks,
                                         std::uint32_t frame_delay,
                                         std::uint32_t local_player_index)
{
    p1_character = std::max(kRollbackMinCharacter, std::min(p1_character, kRollbackMaxCharacter));
    p2_character = std::max(kRollbackMinCharacter, std::min(p2_character, kRollbackMaxCharacter));
    stocks = std::max(kRollbackMinStocks, std::min(stocks, kRollbackMaxStocks));
    frame_delay = std::min<std::uint32_t>(frame_delay, 30);
    local_player_index = std::min<std::uint32_t>(local_player_index, kRollbackMaxControllers - 1);

    rollback_reset_session_modes();
    rollback_clear_frame_slots();
    sRollbackNetplay.enabled = true;
    sRollbackNetplay.test_delay_frames = 0;
    sRollbackNetplay.test_delay_controller = local_player_index;
    sRollbackNetplay.p1_character = p1_character;
    sRollbackNetplay.p2_character = p2_character;
    sRollbackNetplay.stocks = stocks;
    sRollbackNetplay.netplay_match_active = true;
    sRollbackNetplay.netplay_local_player_index = local_player_index;
    sRollbackNetplay.netplay_frame_delay = frame_delay;
    sRollbackNetplay.netplay_hash_audit_until = 120;
    sRollbackNetplay.netplay_has_last_remote_pad = false;
    sRollbackNetplay.netplay_has_local_input_submit_frame = false;
    sRollbackNetplay.netplay_last_local_input_submit_frame = UINT32_MAX;
    sRollbackNetplay.netplay_has_local_input_producer_frame = false;
    sRollbackNetplay.netplay_next_local_input_producer_frame = 0;
    sRollbackNetplay.netplay_has_last_physical_local_pad = false;
    sRollbackNetplay.netplay_last_physical_local_pad_size = 0;
    sRollbackNetplay.netplay_pace_stalls = 0;
    sRollbackNetplay.netplay_pace_stall_streak = 0;
    sRollbackNetplay.netplay_pace_stall_max_streak = 0;
    sRollbackNetplay.netplay_pace_sleep_us = kNetplayBasePaceSleepUs;
    rollback_reset_netplay_timesync();
    std::memset(sRollbackNetplay.netplay_last_remote_pad, 0, sizeof(sRollbackNetplay.netplay_last_remote_pad));
    std::memset(sRollbackNetplay.netplay_last_physical_local_pad, 0, sizeof(sRollbackNetplay.netplay_last_physical_local_pad));

    if (sRollbackNetplay.record_netplay_replays) {
        const char* replay_prefix = (local_player_index == 0) ? "netplay_host" : "netplay_client";
        if (rollback_begin_recording_file(replay_prefix)) {
            rollback_log("SSB64 netplay replay: recording %s side to %s\n",
                         replay_prefix,
                         sRollbackNetplay.active_replay_path.c_str());
        } else {
            rollback_log("SSB64 netplay replay: failed to start %s-side recording\n", replay_prefix);
        }
    }

    const int started = port_diag_start_rollback_vs_battle(static_cast<int>(p1_character),
                                                           static_cast<int>(p2_character),
                                                           static_cast<int>(stocks));
    rollback_log("SSB64 netplay: synced match start p1=%u p2=%u stocks=%u net_delay=%u local_delay=0 local=%u ok=%d\n",
                 p1_character,
                 p2_character,
                 stocks,
                 frame_delay,
                 local_player_index + 1,
                 started);
    return started != 0;
}

void rollback_netplay_end_frame(std::uint32_t host_frame)
{
    if (!sRollbackNetplay.battle_active) {
        return;
    }

    sRollbackNetplay.host_frame = host_frame;

    if (sRollbackNetplay.netplay_match_active && !sRollbackNetplay.rollback_simulation_active) {
        std::uint32_t mispredict_frame = 0;
        if (ssb64::NetplayConsumeMispredictFrame(&mispredict_frame)) {
            if (mispredict_frame <= sRollbackNetplay.battle_frame) {
                const std::uint32_t target_frame = sRollbackNetplay.battle_frame;
                const std::uint32_t rollback_window = (sRollbackNetplay.battle_frame - mispredict_frame) + 1;
                rollback_log("SSB64 netplay: remote input mismatch frame=%u target=%u window=%u\n",
                             mispredict_frame,
                             target_frame,
                             rollback_window);
                sRollbackNetplay.netplay_debug_input_log_start = (mispredict_frame > 2) ? (mispredict_frame - 2) : 0;
                sRollbackNetplay.netplay_debug_input_log_end = target_frame + 2;
                ssb64::NetplayDebugLog("MM f=%u t=%u w=%u\n",
                                        mispredict_frame,
                                        target_frame,
                                        rollback_window);
                rollback_begin_simulation(target_frame, rollback_window, true);
                return;
            }
            ssb64::NetplayDebugLog("MD f=%u t=%u why=current_or_future\n",
                                    mispredict_frame,
                                    sRollbackNetplay.battle_frame);
        }
    }

    RollbackFrameSlot& frame_slot = rollback_slot_for_frame(sRollbackNetplay.battle_frame);

    const bool save_history_snapshot =
        !sRollbackNetplay.rollback_simulation_active ||
        (sRollbackNetplay.netplay_match_active && ssb64::NetplayIsMatchActive());
    if (save_history_snapshot) {
        if (frame_slot.snapshot != nullptr && rollback_save_state(sRollbackNetplay.battle_frame, frame_slot.snapshot)) {
            frame_slot.has_snapshot = true;
            sRollbackNetplay.saved_snapshots++;
            if (sRollbackNetplay.rollback_simulation_active &&
                rollback_netplay_should_log_resim_input(sRollbackNetplay.battle_frame)) {
                ssb64::NetplayDebugLog("RS f=%u\n", sRollbackNetplay.battle_frame);
            }
        } else {
            frame_slot.has_snapshot = false;
            sRollbackNetplay.failed_saves++;
            if (sRollbackNetplay.failed_saves <= 3) {
                rollback_log("SSB64 rollback: failed to save battle snapshot for frame %u\n", sRollbackNetplay.battle_frame);
            }
        }
    }

    RollbackStateHashParts state_hash{};
    RollbackStateTrace state_trace{};
    const bool has_state_hash = rollback_hash_state_parts(sRollbackNetplay.battle_frame, &state_hash);
    const bool has_state_trace = rollback_trace_state(sRollbackNetplay.battle_frame, &state_trace);

    if (has_state_hash) {
        if (has_state_trace &&
            (sRollbackNetplay.recording_active || sRollbackNetplay.netplay_match_active)) {
            rollback_store_pending_record_frame(sRollbackNetplay.battle_frame,
                                                frame_slot.game_input,
                                                state_hash,
                                                state_trace,
                                                frame_slot.has_predicted_netplay_input);
        }

        if (sRollbackNetplay.playback_active && sRollbackNetplay.battle_frame < sRollbackNetplay.playback_frames.size()) {
            const RollbackReplayFrame& expected_frame = sRollbackNetplay.playback_frames[sRollbackNetplay.battle_frame];
            const RollbackStateHashParts& expected_hash = expected_frame.hash;
            const std::uint32_t playback_input_frame =
                std::min<std::uint32_t>(sRollbackNetplay.battle_frame + kRollbackPlaybackInputLeadFrames,
                                        static_cast<std::uint32_t>(sRollbackNetplay.playback_frames.size() - 1));
            const std::uint64_t expected_input_hash =
                rollback_hash_input_frame(sRollbackNetplay.playback_frames[playback_input_frame].input);
            const std::uint64_t actual_input_hash = rollback_hash_input_frame(frame_slot.game_input);

            if (state_hash.state == expected_hash.state) {
                sRollbackNetplay.playback_hash_matches++;
                if (sRollbackNetplay.playback_hash_matches <= 3) {
                    rollback_log("SSB64 rollback replay: hash match frame %u state=0x%016llx input=0x%016llx\n",
                                 sRollbackNetplay.battle_frame,
                                 static_cast<unsigned long long>(state_hash.state),
                                 static_cast<unsigned long long>(actual_input_hash));
                }
            } else {
                const bool rng_only_mismatch =
                    has_state_trace &&
                    expected_hash.battle_no_rng == state_hash.battle_no_rng &&
                    expected_hash.stage == state_hash.stage &&
                    expected_hash.fighter_count == state_hash.fighter_count &&
                    expected_hash.item_count == state_hash.item_count &&
                    expected_hash.weapon_count == state_hash.weapon_count &&
                    expected_hash.fighters[0] == state_hash.fighters[0] &&
                    expected_hash.fighters[1] == state_hash.fighters[1] &&
                    expected_hash.fighters[2] == state_hash.fighters[2] &&
                    expected_hash.fighters[3] == state_hash.fighters[3] &&
                    std::memcmp(expected_hash.items, state_hash.items, sizeof(expected_hash.items)) == 0 &&
                    std::memcmp(expected_hash.weapons, state_hash.weapons, sizeof(expected_hash.weapons)) == 0 &&
                    expected_input_hash == actual_input_hash &&
                    rollback_trace_equal_except_rng(expected_frame.trace, state_trace);

                if (rng_only_mismatch) {
                    sRollbackNetplay.playback_rng_only_mismatches++;
                    if (sRollbackNetplay.playback_rng_only_mismatches <= kRollbackHashMismatchLogLimit ||
                        (sRollbackNetplay.playback_rng_only_mismatches % 300) == 0) {
                        ROLLBACK_DEBUG_LOG(RollbackNetplayLogger::ReplayRngMismatch(sRollbackNetplay.battle_frame,
                                                                             expected_frame.trace,
                                                                             state_trace,
                                                                             sRollbackNetplay.playback_rng_only_mismatches));
                    }
                } else {
                    sRollbackNetplay.playback_hash_mismatches++;
                    if (sRollbackNetplay.playback_hash_mismatches <= kRollbackHashMismatchLogLimit ||
                        (sRollbackNetplay.playback_hash_mismatches % 300) == 0) {
                        ROLLBACK_DEBUG_LOG(RollbackNetplayLogger::ReplayHashMismatch(sRollbackNetplay.battle_frame,
                                                                              playback_input_frame,
                                                                              expected_hash,
                                                                              state_hash,
                                                                              expected_frame.trace,
                                                                              state_trace,
                                                                              expected_input_hash,
                                                                              actual_input_hash,
                                                                              sRollbackNetplay.playback_hash_mismatches));
                        if (sRollbackNetplay.playback_hash_mismatches <= 3 && has_state_trace) {
                            ROLLBACK_DEBUG_LOG(RollbackNetplayLogger::TraceDiff(expected_frame.trace, state_trace));
                            ROLLBACK_DEBUG_LOG(RollbackNetplayLogger::StageHazardState("mismatch"));
                        }
                    }
                }
            }

            if (sRollbackNetplay.rollback_simulation_active &&
                sRollbackNetplay.battle_frame == sRollbackNetplay.rollback_simulation_target) {
                sRollbackNetplay.rollback_simulation_active = false;
                if (state_hash.state == expected_hash.state) {
                    sRollbackNetplay.rollback_simulation_passes++;
                    rollback_log("SSB64 rollback resim: PASS start=%u target=%u state=0x%016llx\n",
                                 sRollbackNetplay.rollback_simulation_start,
                                 sRollbackNetplay.rollback_simulation_target,
                                 static_cast<unsigned long long>(state_hash.state));
                    ssb64::NetplayDebugLog("RP s=%u t=%u h=%016llx\n",
                                           sRollbackNetplay.rollback_simulation_start,
                                           sRollbackNetplay.rollback_simulation_target,
                                           static_cast<unsigned long long>(state_hash.state));
                } else {
                    sRollbackNetplay.rollback_simulation_failures++;
                    rollback_log("SSB64 rollback resim: FAIL start=%u target=%u expected=0x%016llx actual=0x%016llx\n",
                                 sRollbackNetplay.rollback_simulation_start,
                                 sRollbackNetplay.rollback_simulation_target,
                                 static_cast<unsigned long long>(expected_hash.state),
                                 static_cast<unsigned long long>(state_hash.state));
                    ssb64::NetplayDebugLog("RX s=%u t=%u eh=%016llx ah=%016llx eb=%016llx ab=%016llx\n",
                                           sRollbackNetplay.rollback_simulation_start,
                                           sRollbackNetplay.rollback_simulation_target,
                                           static_cast<unsigned long long>(expected_hash.state),
                                           static_cast<unsigned long long>(state_hash.state),
                                           static_cast<unsigned long long>(expected_hash.battle),
                                           static_cast<unsigned long long>(state_hash.battle));
                    rollback_log("SSB64 rollback resim: FAIL detail target=%u battle_expected=0x%016llx battle_actual=0x%016llx stage_expected=0x%016llx stage_actual=0x%016llx counts_expected f/i/w=%u/%u/%u counts_actual f/i/w=%u/%u/%u f0_expected=0x%016llx f0_actual=0x%016llx f1_expected=0x%016llx f1_actual=0x%016llx i0_expected=0x%016llx i0_actual=0x%016llx w0_expected=0x%016llx w0_actual=0x%016llx seed_expected=%d seed_actual=%d\n",
                                 sRollbackNetplay.rollback_simulation_target,
                                 static_cast<unsigned long long>(expected_hash.battle),
                                 static_cast<unsigned long long>(state_hash.battle),
                                 static_cast<unsigned long long>(expected_hash.stage),
                                 static_cast<unsigned long long>(state_hash.stage),
                                 expected_hash.fighter_count,
                                 expected_hash.item_count,
                                 expected_hash.weapon_count,
                                 state_hash.fighter_count,
                                 state_hash.item_count,
                                 state_hash.weapon_count,
                                 static_cast<unsigned long long>(expected_hash.fighters[0]),
                                 static_cast<unsigned long long>(state_hash.fighters[0]),
                                 static_cast<unsigned long long>(expected_hash.fighters[1]),
                                 static_cast<unsigned long long>(state_hash.fighters[1]),
                                 static_cast<unsigned long long>(expected_hash.items[0]),
                                 static_cast<unsigned long long>(state_hash.items[0]),
                                 static_cast<unsigned long long>(expected_hash.weapons[0]),
                                 static_cast<unsigned long long>(state_hash.weapons[0]),
                                 expected_frame.trace.random_seed,
                                 has_state_trace ? state_trace.random_seed : 0);
                    if (has_state_trace) {
                        ROLLBACK_DEBUG_LOG(RollbackNetplayLogger::TraceDiff(expected_frame.trace, state_trace));
                        ROLLBACK_DEBUG_LOG(RollbackNetplayLogger::StageHazardState("resim-fail"));
                    }

                    rollback_recover_target_snapshot(sRollbackNetplay.rollback_simulation_target, "fail");
                }
            }

            if (sRollbackNetplay.stress_test_enabled &&
                !sRollbackNetplay.rollback_simulation_active &&
                sRollbackNetplay.battle_frame == sRollbackNetplay.stress_test_next_target &&
                sRollbackNetplay.stress_test_next_target < sRollbackNetplay.playback_frames.size()) {
                const std::uint32_t stress_target = sRollbackNetplay.stress_test_next_target;
                sRollbackNetplay.stress_test_next_target += sRollbackNetplay.stress_test_interval;

                if (stress_target + 1 >= sRollbackNetplay.playback_frames.size()) {
                    sRollbackNetplay.stress_test_enabled = false;
                    rollback_log("SSB64 rollback stress: complete before terminal frame target=%u frames=%zu\n",
                                 stress_target,
                                 sRollbackNetplay.playback_frames.size());
                    return;
                }

                rollback_log("SSB64 rollback stress: rewind target=%u window=%u next=%u\n",
                             stress_target,
                             sRollbackNetplay.stress_test_window,
                             sRollbackNetplay.stress_test_next_target);
                rollback_begin_simulation(stress_target, sRollbackNetplay.stress_test_window);
            }

        } else if (sRollbackNetplay.rollback_simulation_active &&
                   sRollbackNetplay.battle_frame == sRollbackNetplay.rollback_simulation_target) {
            RollbackFrameSlot& target_slot = rollback_slot_for_frame(sRollbackNetplay.battle_frame);
            if (target_slot.snapshot != nullptr && rollback_save_state(sRollbackNetplay.battle_frame, target_slot.snapshot)) {
                target_slot.has_snapshot = true;
                sRollbackNetplay.saved_snapshots++;
            } else {
                target_slot.has_snapshot = false;
                sRollbackNetplay.failed_saves++;
                rollback_log("SSB64 rollback resim: failed to save target snapshot frame=%u\n",
                             sRollbackNetplay.battle_frame);
            }
            sRollbackNetplay.rollback_simulation_active = false;
            sRollbackNetplay.rollback_simulation_passes++;
            sRollbackNetplay.netplay_hash_audit_until =
                std::max(sRollbackNetplay.netplay_hash_audit_until,
                         sRollbackNetplay.rollback_simulation_target + 120);
            rollback_log("SSB64 netplay resim: complete start=%u target=%u state=0x%016llx\n",
                         sRollbackNetplay.rollback_simulation_start,
                         sRollbackNetplay.rollback_simulation_target,
                         static_cast<unsigned long long>(state_hash.state));
        }
        const std::uint32_t record_commit_delay = rollback_record_commit_delay_frames();
        if (!sRollbackNetplay.rollback_simulation_active &&
            sRollbackNetplay.battle_frame >= record_commit_delay) {
            const std::uint32_t commit_through_frame =
                sRollbackNetplay.battle_frame - record_commit_delay;
            rollback_commit_recording_frames(commit_through_frame);
            rollback_commit_netplay_hashes(commit_through_frame);
        }
        if (rollback_crash_log_is_active()) {
            rollback_crash_log_external("F f=%u h=%u s=%016llx b=%016llx p0=%016llx p1=%016llx sv=%u fl=%u r=%d\n",
                                        sRollbackNetplay.battle_frame,
                                        sRollbackNetplay.host_frame,
                                        static_cast<unsigned long long>(state_hash.state),
                                        static_cast<unsigned long long>(state_hash.battle),
                                        static_cast<unsigned long long>(state_hash.fighters[0]),
                                        static_cast<unsigned long long>(state_hash.fighters[1]),
                                        sRollbackNetplay.saved_snapshots,
                                        sRollbackNetplay.failed_saves,
                                        sRollbackNetplay.rollback_simulation_active ? 1 : 0);
        }
    } else if (sRollbackNetplay.recording_active || sRollbackNetplay.playback_active) {
        rollback_log("SSB64 rollback replay: failed to hash frame %u\n", sRollbackNetplay.battle_frame);
    }

    if (sRollbackNetplay.rollback_simulation_active) {
        rollback_sanitize_after_frame();
    }
    sRollbackNetplay.battle_frame++;
}

bool rollback_netplay_get_latest_input(RollbackInputFrame* out_frame)
{
    if (out_frame == nullptr || sRollbackNetplay.battle_frame == 0) {
        return false;
    }

    const std::uint32_t latest_frame = sRollbackNetplay.battle_frame - 1;
    const RollbackFrameSlot& latest_slot = rollback_slot_for_frame(latest_frame);

    if (!rollback_slot_matches_frame(latest_slot, latest_frame)) {
        return false;
    }

    *out_frame = latest_slot.game_input;
    return true;
}

bool rollback_netplay_load_state_for_frame(std::uint32_t frame)
{
    RollbackFrameSlot& frame_slot = rollback_slot_for_frame(frame);

    if (!sRollbackNetplay.enabled || !frame_slot.has_snapshot || frame_slot.snapshot == nullptr) {
        return false;
    }
    return rollback_load_state(frame_slot.snapshot);
}

extern "C" int rollback_netplay_is_resim_active(void)
{
    return sRollbackNetplay.rollback_simulation_active ? 1 : 0;
}

extern "C" std::uint32_t rollback_netplay_get_resim_start_frame(void)
{
    return sRollbackNetplay.rollback_simulation_start;
}

extern "C" std::uint32_t rollback_netplay_get_resim_target_frame(void)
{
    return sRollbackNetplay.rollback_simulation_target;
}

extern "C" int rollback_vfx_disabled(void)
{
    return sRollbackNetplay.disable_vfx ? 1 : 0;
}

extern "C" int rollback_effect_gobjs_disabled(void)
{
    return (sRollbackNetplay.disable_vfx ||
            sRollbackNetplay.disable_effect_gobjs ||
            (sRollbackNetplay.enabled && sRollbackNetplay.battle_active)) ? 1 : 0;
}

extern "C" int rollback_particles_disabled(void)
{
    return (sRollbackNetplay.disable_vfx ||
            sRollbackNetplay.disable_particles ||
            (sRollbackNetplay.enabled && sRollbackNetplay.battle_active)) ? 1 : 0;
}

extern "C" int rollback_effect_render_disabled(void)
{
    return (sRollbackNetplay.disable_vfx || sRollbackNetplay.disable_effect_render) ? 1 : 0;
}



