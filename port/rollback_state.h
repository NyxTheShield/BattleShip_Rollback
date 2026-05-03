#pragma once

#include <cstddef>
#include <cstdint>

struct RollbackSnapshot;

struct RollbackStateHashParts {
    uint64_t state;
    uint64_t battle;
    uint64_t battle_no_rng;
    uint64_t stage;
    uint64_t fighters[4];
    uint64_t items[16];
    uint64_t weapons[128];
    uint32_t fighter_count;
    uint32_t item_count;
    uint32_t weapon_count;
};

struct RollbackFighterTrace {
    int32_t fkind;
    int32_t pkind;
    uint8_t player;
    uint8_t stock_count;
    int32_t status_id;
    int32_t motion_id;
    uint32_t status_total_tics;
    int32_t percent_damage;
    uint32_t hitlag_tics;
    int32_t lr;
    int32_t ga;
    float translate[3];
    float gobj_anim_frame;
    float root_anim_wait;
    float root_anim_speed;
    float root_anim_frame;
    float vel_air[3];
    float vel_ground[3];
    float vel_damage_ground;
    uint16_t button_hold;
    uint16_t button_tap;
    uint16_t button_release;
    int8_t stick_x;
    int8_t stick_y;
    int8_t stick_prev_x;
    int8_t stick_prev_y;
};

struct RollbackStateTrace {
    uint32_t frame_number;
    int32_t random_seed;
    uint32_t item_spawn_wait;
    int32_t item_force_monster_kind;
    uint8_t game_status;
    uint32_t time_remain;
    uint32_t time_passed;
    uint32_t fighter_count;
    RollbackFighterTrace fighters[4];
};

struct RollbackStageHazardTrace {
    uint8_t pupupu_whispy_status;
    uint16_t pupupu_whispy_wind_wait;
    uint16_t pupupu_whispy_wind_duration;
    int8_t pupupu_lr_players;
    uint8_t pupupu_flowers_back_status;
    uint8_t pupupu_flowers_back_wait;
    uint8_t pupupu_flowers_front_status;
    uint8_t pupupu_flowers_front_wait;
    int8_t pupupu_whispy_eyes_status;
    int8_t pupupu_whispy_mouth_status;
    int8_t pupupu_whispy_eyes_texture;
    int8_t pupupu_whispy_mouth_texture;
    int32_t random_seed;
};

void rollback_init();
void rollback_shutdown();

RollbackSnapshot* rollback_create_snapshot();
void rollback_destroy_snapshot(RollbackSnapshot* snapshot);

bool rollback_save_state(uint32_t frame, RollbackSnapshot* snapshot);
bool rollback_load_state(const RollbackSnapshot* snapshot);
void rollback_sanitize_after_frame();
bool rollback_validate_snapshot(const RollbackSnapshot* snapshot);
bool rollback_hash_state(uint32_t frame, uint64_t* out_hash);
bool rollback_hash_state_parts(uint32_t frame, RollbackStateHashParts* out_parts);
bool rollback_trace_state(uint32_t frame, RollbackStateTrace* out_trace);
bool rollback_trace_stage_hazards(RollbackStageHazardTrace* out_trace);
std::size_t rollback_get_snapshot_size();
