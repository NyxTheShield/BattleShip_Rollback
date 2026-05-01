#include "rollback_state.h"

#include <stdint.h>
#include <string.h>

#ifndef _Static_assert
#define _Static_assert static_assert
#endif

extern "C" {
#include <ft/fighter.h>
#include <ft/ftdef.h>
#include <ft/ftmanager.h>
#include <it/item.h>
#include <it/itdef.h>
#include <it/itmain.h>
#include <sc/scmanager.h>
#include <sc/sctypes.h>
#include <sys/controller.h>
#include <sys/objman.h>
#include <sys/utils.h>
#include <wp/weapon.h>
#include <wp/wpdef.h>
#include <wp/wpmain.h>

extern ControllerInfo sSYControllerDescs[MAXCONTROLLERS];
extern OSContPad sSYControllerData[MAXCONTROLLERS];
extern s32 sFTMainHitLogID;
extern FTHitLog sFTMainHitLogs[10];
extern GObjProcess *sGCProcessHead;
extern GObjProcess *sGCProcessQueue[6];
extern u32 sGCProcessesActive;
extern GObj *sGCCommonLinks[GC_COMMON_MAX_LINKS];
extern GObj *sGCCommonHead;
extern GObj *sGCCommonDLLinks[GC_COMMON_MAX_DLLINKS];
extern u32 sGCCommonsActiveNum;
extern XObj *sGCMatrixHead;
extern u32 sGCMatrixesActiveNum;
extern AObj *sGCAnimHead;
extern u32 sGCAnimsActiveNum;
extern MObj *sGCMaterialHead;
extern u32 sGCMaterialsActive;
extern DObj *sGCDrawHead;
extern u32 sGCDrawsActiveNum;
extern SObj *sGCSpriteHead;
extern u32 sGCSpritesActiveNum;
extern CObj *sGCCameraHead;
extern u32 sGCCamerasActiveNum;
extern ITStruct *gITManagerStructsAllocFree;
extern WPStruct *sWPManagerStructsAllocFree;
extern u32 sWPManagerGroupID;
}

namespace {

constexpr std::size_t kRollbackMaxFighters = 4;
constexpr std::size_t kRollbackMaxItems = 16;
constexpr std::size_t kRollbackMaxWeapons = 32;
constexpr std::size_t kRollbackFighterJointSlots = FTPARTS_JOINT_NUM_MAX;
constexpr std::size_t kRollbackMaxFighterDObjs = 128;
constexpr std::size_t kRollbackMaxObjectDObjs = 32;
constexpr std::size_t kRollbackMaxDObjXObjs = 5;
constexpr std::size_t kRollbackMaxDObjAObjs = 16;
constexpr std::size_t kRollbackMaxGObjProcesses = 4;
constexpr std::uint64_t kRollbackHashOffset = 14695981039346656037ull;
constexpr std::uint64_t kRollbackHashPrime = 1099511628211ull;

} // namespace

struct RollbackDObjExtraState {
    std::uint32_t xobj_count;
    XObj* xobjs[kRollbackMaxDObjXObjs];
    XObj xobj_states[kRollbackMaxDObjXObjs];
    std::uint32_t aobj_count;
    AObj* aobjs[kRollbackMaxDObjAObjs];
    AObj aobj_states[kRollbackMaxDObjAObjs];
    FTParts* fighter_parts;
    FTParts fighter_parts_state;
};

struct RollbackGObjProcessState {
    std::uint32_t process_count;
    GObjProcess* processes[kRollbackMaxGObjProcesses];
    GObjProcess process_states[kRollbackMaxGObjProcesses];
};

struct RollbackAllocatorState {
    GObjProcess* process_head;
    GObjProcess* process_queue[6];
    std::uint32_t processes_active;
    GObj* common_head;
    GObj* common_links[GC_COMMON_MAX_LINKS];
    GObj* common_links_tail[GC_COMMON_MAX_LINKS];
    GObj* common_dl_links[GC_COMMON_MAX_DLLINKS];
    GObj* common_dl_links_tail[GC_COMMON_MAX_DLLINKS];
    std::uint32_t commons_active;
    XObj* matrix_head;
    std::uint32_t matrixes_active;
    AObj* anim_head;
    std::uint32_t anims_active;
    MObj* material_head;
    std::uint32_t materials_active;
    DObj* draw_head;
    std::uint32_t draws_active;
    SObj* sprite_head;
    std::uint32_t sprites_active;
    CObj* camera_head;
    std::uint32_t cameras_active;
    ITStruct* item_structs_alloc_free;
    WPStruct* weapon_structs_alloc_free;
    std::uint32_t weapon_group_id;
};

struct RollbackSnapshot {
    std::uint32_t frame_number;
    std::int32_t random_seed;
    RollbackAllocatorState allocators;

    SCBattleState battle_state;
    ControllerInfo controller_descs[MAXCONTROLLERS];
    OSContPad controller_data[MAXCONTROLLERS];
    SYController controller_devices[MAXCONTROLLERS];
    SYController controller_main;
    std::int8_t controller_device_statuses[MAXCONTROLLERS];
    std::uint32_t controller_connected_num;
    sb32 controller_is_update_data;
    std::uint32_t ft_manager_players_num;
    std::uint16_t ft_manager_motion_count;
    std::uint16_t ft_manager_stat_update_count;
    sb32 ft_main_is_damage_detect[GMCOMMON_PLAYERS_MAX];
    sb32 ft_main_is_attack_detect[GMCOMMON_PLAYERS_MAX];
    std::int32_t ft_main_hit_log_id;
    FTHitLog ft_main_hit_logs[10];

    std::uint32_t fighter_count;
    GObj* fighter_gobjs[kRollbackMaxFighters];
    GObj fighter_gobj_states[kRollbackMaxFighters];
    RollbackGObjProcessState fighter_process_states[kRollbackMaxFighters];
    FTStruct fighters[kRollbackMaxFighters];
    std::uint32_t fighter_joint_counts[kRollbackMaxFighters];
    DObj* fighter_joint_dobjs[kRollbackMaxFighters][kRollbackMaxFighterDObjs];
    DObj fighter_joint_states[kRollbackMaxFighters][kRollbackMaxFighterDObjs];
    RollbackDObjExtraState fighter_joint_extra_states[kRollbackMaxFighters][kRollbackMaxFighterDObjs];

    std::uint32_t item_count;
    GObj* item_gobjs[kRollbackMaxItems];
    GObj item_gobj_states[kRollbackMaxItems];
    RollbackGObjProcessState item_process_states[kRollbackMaxItems];
    ITStruct items[kRollbackMaxItems];
    std::uint32_t item_dobj_counts[kRollbackMaxItems];
    DObj* item_dobjs[kRollbackMaxItems][kRollbackMaxObjectDObjs];
    DObj item_dobj_states[kRollbackMaxItems][kRollbackMaxObjectDObjs];
    RollbackDObjExtraState item_dobj_extra_states[kRollbackMaxItems][kRollbackMaxObjectDObjs];

    std::uint32_t weapon_count;
    GObj* weapon_gobjs[kRollbackMaxWeapons];
    GObj weapon_gobj_states[kRollbackMaxWeapons];
    RollbackGObjProcessState weapon_process_states[kRollbackMaxWeapons];
    WPStruct weapons[kRollbackMaxWeapons];
    std::uint32_t weapon_dobj_counts[kRollbackMaxWeapons];
    DObj* weapon_dobjs[kRollbackMaxWeapons][kRollbackMaxObjectDObjs];
    DObj weapon_dobj_states[kRollbackMaxWeapons][kRollbackMaxObjectDObjs];
    RollbackDObjExtraState weapon_dobj_extra_states[kRollbackMaxWeapons][kRollbackMaxObjectDObjs];
};

namespace {

template <std::size_t MaxObjects, typename State, typename Getter>
std::uint32_t rollback_capture_objects(
    std::int32_t link_id,
    GObj* (&gobjs)[MaxObjects],
    State (&states)[MaxObjects],
    Getter get_state)
{
    std::uint32_t object_count = 0;
    GObj* current_gobj = gGCCommonLinks[link_id];

    while (current_gobj != nullptr && object_count < MaxObjects) {
        State* current_state = get_state(current_gobj);

        if (current_state != nullptr) {
            gobjs[object_count] = current_gobj;
            states[object_count] = *current_state;
            object_count++;
        }
        current_gobj = current_gobj->link_next;
    }
    return object_count;
}

template <std::size_t MaxObjects>
bool rollback_matches_object_list(std::int32_t link_id, GObj* const (&gobjs)[MaxObjects], std::uint32_t object_count)
{
    std::uint32_t object_index = 0;
    GObj* current_gobj = gGCCommonLinks[link_id];

    while (current_gobj != nullptr && object_index < object_count) {
        if (current_gobj != gobjs[object_index]) {
            return false;
        }
        current_gobj = current_gobj->link_next;
        object_index++;
    }
    return current_gobj == nullptr && object_index == object_count;
}

template <std::size_t MaxObjects>
bool rollback_contains_object(GObj* const (&gobjs)[MaxObjects], std::uint32_t object_count, GObj* gobj)
{
    for (std::uint32_t object_index = 0; object_index < object_count; object_index++) {
        if (gobjs[object_index] == gobj) {
            return true;
        }
    }
    return false;
}

template <std::size_t MaxObjects>
void rollback_prune_extra_objects(
    std::int32_t link_id,
    GObj* const (&gobjs)[MaxObjects],
    std::uint32_t object_count,
    void (*destroy_object)(GObj*))
{
    GObj* current_gobj = gGCCommonLinks[link_id];

    while (current_gobj != nullptr) {
        GObj* next_gobj = current_gobj->link_next;

        if (!rollback_contains_object(gobjs, object_count, current_gobj)) {
            destroy_object(current_gobj);
        }
        current_gobj = next_gobj;
    }
}

template <std::size_t MaxObjects, typename State, typename Getter>
bool rollback_restore_objects(
    std::int32_t link_id,
    GObj* const (&gobjs)[MaxObjects],
    State const (&states)[MaxObjects],
    std::uint32_t object_count,
    Getter get_state)
{
    if (!rollback_matches_object_list(link_id, gobjs, object_count)) {
        return false;
    }

    for (std::uint32_t object_index = 0; object_index < object_count; object_index++) {
        State* current_state = get_state(gobjs[object_index]);

        if (current_state == nullptr) {
            return false;
        }
        *current_state = states[object_index];
    }
    return true;
}

template <std::size_t MaxObjects>
void rollback_capture_gobjs(GObj* const (&gobjs)[MaxObjects], GObj (&gobj_states)[MaxObjects], std::uint32_t object_count)
{
    for (std::uint32_t object_index = 0; object_index < object_count; object_index++) {
        if (gobjs[object_index] != nullptr) {
            gobj_states[object_index] = *gobjs[object_index];
        }
    }
}

template <std::size_t MaxObjects>
bool rollback_restore_gobjs(GObj* const (&gobjs)[MaxObjects], GObj const (&gobj_states)[MaxObjects], std::uint32_t object_count)
{
    for (std::uint32_t object_index = 0; object_index < object_count; object_index++) {
        if (gobjs[object_index] == nullptr) {
            return false;
        }
        *gobjs[object_index] = gobj_states[object_index];
    }
    return true;
}

void rollback_capture_allocator_state(RollbackAllocatorState* state)
{
    state->process_head = sGCProcessHead;
    memcpy(state->process_queue, sGCProcessQueue, sizeof(state->process_queue));
    state->processes_active = sGCProcessesActive;
    state->common_head = sGCCommonHead;
    memcpy(state->common_links, gGCCommonLinks, sizeof(state->common_links));
    memcpy(state->common_links_tail, sGCCommonLinks, sizeof(state->common_links_tail));
    memcpy(state->common_dl_links, gGCCommonDLLinks, sizeof(state->common_dl_links));
    memcpy(state->common_dl_links_tail, sGCCommonDLLinks, sizeof(state->common_dl_links_tail));
    state->commons_active = sGCCommonsActiveNum;
    state->matrix_head = sGCMatrixHead;
    state->matrixes_active = sGCMatrixesActiveNum;
    state->anim_head = sGCAnimHead;
    state->anims_active = sGCAnimsActiveNum;
    state->material_head = sGCMaterialHead;
    state->materials_active = sGCMaterialsActive;
    state->draw_head = sGCDrawHead;
    state->draws_active = sGCDrawsActiveNum;
    state->sprite_head = sGCSpriteHead;
    state->sprites_active = sGCSpritesActiveNum;
    state->camera_head = sGCCameraHead;
    state->cameras_active = sGCCamerasActiveNum;
    state->item_structs_alloc_free = gITManagerStructsAllocFree;
    state->weapon_structs_alloc_free = sWPManagerStructsAllocFree;
    state->weapon_group_id = sWPManagerGroupID;
}

void rollback_restore_allocator_state(const RollbackAllocatorState* state)
{
    sGCProcessHead = state->process_head;
    memcpy(sGCProcessQueue, state->process_queue, sizeof(state->process_queue));
    sGCProcessesActive = state->processes_active;
    sGCCommonHead = state->common_head;
    memcpy(gGCCommonLinks, state->common_links, sizeof(state->common_links));
    memcpy(sGCCommonLinks, state->common_links_tail, sizeof(state->common_links_tail));
    memcpy(gGCCommonDLLinks, state->common_dl_links, sizeof(state->common_dl_links));
    memcpy(sGCCommonDLLinks, state->common_dl_links_tail, sizeof(state->common_dl_links_tail));
    sGCCommonsActiveNum = state->commons_active;
    sGCMatrixHead = state->matrix_head;
    sGCMatrixesActiveNum = state->matrixes_active;
    sGCAnimHead = state->anim_head;
    sGCAnimsActiveNum = state->anims_active;
    sGCMaterialHead = state->material_head;
    sGCMaterialsActive = state->materials_active;
    sGCDrawHead = state->draw_head;
    sGCDrawsActiveNum = state->draws_active;
    sGCSpriteHead = state->sprite_head;
    sGCSpritesActiveNum = state->sprites_active;
    sGCCameraHead = state->camera_head;
    sGCCamerasActiveNum = state->cameras_active;
    gITManagerStructsAllocFree = state->item_structs_alloc_free;
    sWPManagerStructsAllocFree = state->weapon_structs_alloc_free;
    sWPManagerGroupID = state->weapon_group_id;
}

void rollback_capture_gobj_processes(GObj* gobj, RollbackGObjProcessState* process_state)
{
    process_state->process_count = 0;

    if (gobj == nullptr) {
        return;
    }
    for (GObjProcess* process = gobj->gobjproc_head;
         process != nullptr && process_state->process_count < kRollbackMaxGObjProcesses;
         process = process->link_next) {
        process_state->processes[process_state->process_count] = process;
        process_state->process_states[process_state->process_count] = *process;
        process_state->process_count++;
    }
}

bool rollback_restore_gobj_processes(const RollbackGObjProcessState* process_state)
{
    if (process_state->process_count > kRollbackMaxGObjProcesses) {
        return false;
    }

    for (std::uint32_t process_index = 0; process_index < process_state->process_count; process_index++) {
        GObjProcess* process = process_state->processes[process_index];

        if (process == nullptr) {
            return false;
        }
        *process = process_state->process_states[process_index];
    }
    return true;
}

template <std::size_t MaxObjects>
void rollback_capture_gobj_processes_all(
    GObj* const (&gobjs)[MaxObjects],
    RollbackGObjProcessState (&process_states)[MaxObjects],
    std::uint32_t object_count)
{
    for (std::uint32_t object_index = 0; object_index < object_count; object_index++) {
        rollback_capture_gobj_processes(gobjs[object_index], &process_states[object_index]);
    }
}

template <std::size_t MaxObjects>
bool rollback_restore_gobj_processes_all(
    RollbackGObjProcessState const (&process_states)[MaxObjects],
    std::uint32_t object_count)
{
    for (std::uint32_t object_index = 0; object_index < object_count; object_index++) {
        if (!rollback_restore_gobj_processes(&process_states[object_index])) {
            return false;
        }
    }
    return true;
}

void rollback_capture_dobj_extra_state(DObj* dobj, RollbackDObjExtraState* extra_state, bool include_fighter_parts)
{
    if (dobj == nullptr || extra_state == nullptr) {
        return;
    }

    extra_state->xobj_count = 0;
    const std::uint32_t xobj_count = (dobj->xobjs_num < kRollbackMaxDObjXObjs) ? dobj->xobjs_num : kRollbackMaxDObjXObjs;
    for (std::uint32_t xobj_index = 0; xobj_index < xobj_count; xobj_index++) {
        XObj* xobj = dobj->xobjs[xobj_index];

        if (xobj != nullptr) {
            extra_state->xobjs[extra_state->xobj_count] = xobj;
            extra_state->xobj_states[extra_state->xobj_count] = *xobj;
            extra_state->xobj_count++;
        }
    }

    extra_state->aobj_count = 0;
    for (AObj* aobj = dobj->aobj; aobj != nullptr && extra_state->aobj_count < kRollbackMaxDObjAObjs; aobj = aobj->next) {
        extra_state->aobjs[extra_state->aobj_count] = aobj;
        extra_state->aobj_states[extra_state->aobj_count] = *aobj;
        extra_state->aobj_count++;
    }

    extra_state->fighter_parts = nullptr;
    if (include_fighter_parts && dobj->user_data.p != nullptr) {
        extra_state->fighter_parts = ftGetParts(dobj);
        extra_state->fighter_parts_state = *extra_state->fighter_parts;
    }
}

bool rollback_restore_dobj_extra_state(const RollbackDObjExtraState* extra_state)
{
    if (extra_state == nullptr ||
        extra_state->xobj_count > kRollbackMaxDObjXObjs ||
        extra_state->aobj_count > kRollbackMaxDObjAObjs) {
        return false;
    }

    for (std::uint32_t xobj_index = 0; xobj_index < extra_state->xobj_count; xobj_index++) {
        if (extra_state->xobjs[xobj_index] == nullptr) {
            return false;
        }
        *extra_state->xobjs[xobj_index] = extra_state->xobj_states[xobj_index];
    }

    for (std::uint32_t aobj_index = 0; aobj_index < extra_state->aobj_count; aobj_index++) {
        if (extra_state->aobjs[aobj_index] == nullptr) {
            return false;
        }
        *extra_state->aobjs[aobj_index] = extra_state->aobj_states[aobj_index];
    }
    if (extra_state->fighter_parts != nullptr) {
        *extra_state->fighter_parts = extra_state->fighter_parts_state;
    }
    return true;
}

bool rollback_capture_fighter_dobj_if_new(RollbackSnapshot* snapshot, std::uint32_t fighter_index, DObj* dobj, std::uint32_t* dobj_count)
{
    if (dobj == nullptr) {
        return true;
    }

    for (std::uint32_t joint_index = 0; joint_index < *dobj_count; joint_index++) {
        if (snapshot->fighter_joint_dobjs[fighter_index][joint_index] == dobj) {
            return true;
        }
    }

    if (*dobj_count >= kRollbackMaxFighterDObjs) {
        return false;
    }

    const std::uint32_t current_index = (*dobj_count)++;

    snapshot->fighter_joint_dobjs[fighter_index][current_index] = dobj;
    snapshot->fighter_joint_states[fighter_index][current_index] = *dobj;
    rollback_capture_dobj_extra_state(dobj, &snapshot->fighter_joint_extra_states[fighter_index][current_index], true);

    return true;
}

bool rollback_capture_fighter_dobj_tree(RollbackSnapshot* snapshot, std::uint32_t fighter_index, DObj* dobj, std::uint32_t* dobj_count)
{
    for (DObj* current_dobj = dobj; current_dobj != nullptr; current_dobj = current_dobj->sib_next) {
        if (!rollback_capture_fighter_dobj_if_new(snapshot, fighter_index, current_dobj, dobj_count)) {
            return false;
        }

        if (current_dobj->child != nullptr) {
            if (!rollback_capture_fighter_dobj_tree(snapshot, fighter_index, current_dobj->child, dobj_count)) {
                return false;
            }
        }
    }
    return true;
}

bool rollback_capture_fighter_dobjs(RollbackSnapshot* snapshot)
{
    for (std::uint32_t fighter_index = 0; fighter_index < snapshot->fighter_count; fighter_index++) {
        const FTStruct& fighter = snapshot->fighters[fighter_index];
        std::uint32_t joint_count = 0;

        for (std::uint32_t joint_index = 0; joint_index < kRollbackFighterJointSlots; joint_index++) {
            if (!rollback_capture_fighter_dobj_if_new(snapshot, fighter_index, fighter.joints[joint_index], &joint_count)) {
                return false;
            }
        }

        if (snapshot->fighter_gobjs[fighter_index] != nullptr &&
            snapshot->fighter_gobjs[fighter_index]->obj_kind == nGCCommonAppendDObj &&
            snapshot->fighter_gobjs[fighter_index]->obj != nullptr) {
            if (!rollback_capture_fighter_dobj_tree(
                snapshot,
                fighter_index,
                DObjGetStruct(snapshot->fighter_gobjs[fighter_index]),
                &joint_count)) {
                return false;
            }
        }
        snapshot->fighter_joint_counts[fighter_index] = joint_count;
    }
    return true;
}

bool rollback_restore_fighter_dobjs(const RollbackSnapshot* snapshot)
{
    for (std::uint32_t fighter_index = 0; fighter_index < snapshot->fighter_count; fighter_index++) {
        const std::uint32_t joint_count = snapshot->fighter_joint_counts[fighter_index];

        if (joint_count > kRollbackMaxFighterDObjs) {
            return false;
        }
        for (std::uint32_t joint_index = 0; joint_index < joint_count; joint_index++) {
            DObj* joint = snapshot->fighter_joint_dobjs[fighter_index][joint_index];

            if (joint == nullptr) {
                return false;
            }
            *joint = snapshot->fighter_joint_states[fighter_index][joint_index];
            if (!rollback_restore_dobj_extra_state(&snapshot->fighter_joint_extra_states[fighter_index][joint_index])) {
                return false;
            }
        }
    }
    return true;
}

void rollback_capture_dobj_tree(
    DObj* dobj,
    DObj** dobjs,
    DObj* dobj_states,
    RollbackDObjExtraState* dobj_extra_states,
    std::uint32_t* dobj_count)
{
    for (DObj* current_dobj = dobj; current_dobj != nullptr && *dobj_count < kRollbackMaxObjectDObjs; current_dobj = current_dobj->sib_next) {
        const std::uint32_t current_index = (*dobj_count)++;

        dobjs[current_index] = current_dobj;
        dobj_states[current_index] = *current_dobj;
        rollback_capture_dobj_extra_state(current_dobj, &dobj_extra_states[current_index], false);

        if (current_dobj->child != nullptr) {
            rollback_capture_dobj_tree(current_dobj->child, dobjs, dobj_states, dobj_extra_states, dobj_count);
        }
    }
}

template <std::size_t MaxObjects>
void rollback_capture_object_dobj_trees(
    GObj* const (&gobjs)[MaxObjects],
    std::uint32_t object_count,
    std::uint32_t (&dobj_counts)[MaxObjects],
    DObj* (&dobjs)[MaxObjects][kRollbackMaxObjectDObjs],
    DObj (&dobj_states)[MaxObjects][kRollbackMaxObjectDObjs],
    RollbackDObjExtraState (&dobj_extra_states)[MaxObjects][kRollbackMaxObjectDObjs])
{
    for (std::uint32_t object_index = 0; object_index < object_count; object_index++) {
        dobj_counts[object_index] = 0;

        if (gobjs[object_index] != nullptr && gobjs[object_index]->obj_kind == nGCCommonAppendDObj && gobjs[object_index]->obj != nullptr) {
            rollback_capture_dobj_tree(
                DObjGetStruct(gobjs[object_index]),
                dobjs[object_index],
                dobj_states[object_index],
                dobj_extra_states[object_index],
                &dobj_counts[object_index]);
        }
    }
}

template <std::size_t MaxObjects>
bool rollback_restore_object_dobj_trees(
    std::uint32_t const (&dobj_counts)[MaxObjects],
    DObj* const (&dobjs)[MaxObjects][kRollbackMaxObjectDObjs],
    DObj const (&dobj_states)[MaxObjects][kRollbackMaxObjectDObjs],
    RollbackDObjExtraState const (&dobj_extra_states)[MaxObjects][kRollbackMaxObjectDObjs],
    std::uint32_t object_count)
{
    for (std::uint32_t object_index = 0; object_index < object_count; object_index++) {
        if (dobj_counts[object_index] > kRollbackMaxObjectDObjs) {
            return false;
        }
        for (std::uint32_t dobj_index = 0; dobj_index < dobj_counts[object_index]; dobj_index++) {
            DObj* dobj = dobjs[object_index][dobj_index];

            if (dobj == nullptr) {
                return false;
            }
            *dobj = dobj_states[object_index][dobj_index];
            if (!rollback_restore_dobj_extra_state(&dobj_extra_states[object_index][dobj_index])) {
                return false;
            }
        }
    }
    return true;
}

bool rollback_word_looks_like_pointer(std::uintptr_t word)
{
    return word >= 0x10000u;
}

void rollback_scrub_pointer_like_words(void* data, std::size_t size)
{
    auto* bytes = static_cast<unsigned char*>(data);
    const std::size_t word_size = sizeof(std::uintptr_t);

    for (std::size_t offset = 0; offset + word_size <= size; offset += word_size) {
        std::uintptr_t word = 0;
        memcpy(&word, bytes + offset, word_size);

        if (rollback_word_looks_like_pointer(word)) {
            memset(bytes + offset, 0, word_size);
        }
    }
}

std::uint64_t rollback_fnv1a(const void* data, std::size_t size, std::uint64_t hash)
{
    const auto* bytes = static_cast<const unsigned char*>(data);

    for (std::size_t i = 0; i < size; i++) {
        hash ^= bytes[i];
        hash *= kRollbackHashPrime;
    }
    return hash;
}

} // namespace

void rollback_init()
{
}

void rollback_shutdown()
{
}

RollbackSnapshot* rollback_create_snapshot()
{
    return new RollbackSnapshot{};
}

void rollback_destroy_snapshot(RollbackSnapshot* snapshot)
{
    delete snapshot;
}

bool rollback_save_state(std::uint32_t frame, RollbackSnapshot* snapshot)
{
    if (snapshot == nullptr || gSCManagerBattleState == nullptr) {
        return false;
    }

    memset(snapshot, 0, sizeof(*snapshot));

    snapshot->frame_number = frame;
    snapshot->random_seed = syUtilsRandSeed();
    rollback_capture_allocator_state(&snapshot->allocators);
    snapshot->battle_state = *gSCManagerBattleState;
    memcpy(snapshot->controller_descs, sSYControllerDescs, sizeof(snapshot->controller_descs));
    memcpy(snapshot->controller_data, sSYControllerData, sizeof(snapshot->controller_data));
    memcpy(snapshot->controller_devices, gSYControllerDevices, sizeof(snapshot->controller_devices));
    memcpy(snapshot->controller_device_statuses, gSYControllerDeviceStatuses, sizeof(snapshot->controller_device_statuses));
    snapshot->controller_main = gSYControllerMain;
    snapshot->controller_connected_num = gSYControllerConnectedNum;
    snapshot->controller_is_update_data = sSYControllerIsUpdateData;
    snapshot->ft_manager_players_num = gFTManagerPlayersNum;
    snapshot->ft_manager_motion_count = gFTManagerMotionCount;
    snapshot->ft_manager_stat_update_count = gFTManagerStatUpdateCount;
    memcpy(snapshot->ft_main_is_damage_detect, gFTMainIsDamageDetect, sizeof(snapshot->ft_main_is_damage_detect));
    memcpy(snapshot->ft_main_is_attack_detect, gFTMainIsAttackDetect, sizeof(snapshot->ft_main_is_attack_detect));
    snapshot->ft_main_hit_log_id = sFTMainHitLogID;
    memcpy(snapshot->ft_main_hit_logs, sFTMainHitLogs, sizeof(snapshot->ft_main_hit_logs));

    snapshot->fighter_count = rollback_capture_objects(
        nGCCommonLinkIDFighter,
        snapshot->fighter_gobjs,
        snapshot->fighters,
        [](GObj* fighter_gobj) { return ftGetStruct(fighter_gobj); });

    snapshot->item_count = rollback_capture_objects(
        nGCCommonLinkIDItem,
        snapshot->item_gobjs,
        snapshot->items,
        [](GObj* item_gobj) { return itGetStruct(item_gobj); });

    snapshot->weapon_count = rollback_capture_objects(
        nGCCommonLinkIDWeapon,
        snapshot->weapon_gobjs,
        snapshot->weapons,
        [](GObj* weapon_gobj) { return wpGetStruct(weapon_gobj); });

    rollback_capture_gobjs(snapshot->fighter_gobjs, snapshot->fighter_gobj_states, snapshot->fighter_count);
    rollback_capture_gobjs(snapshot->item_gobjs, snapshot->item_gobj_states, snapshot->item_count);
    rollback_capture_gobjs(snapshot->weapon_gobjs, snapshot->weapon_gobj_states, snapshot->weapon_count);
    rollback_capture_gobj_processes_all(snapshot->fighter_gobjs, snapshot->fighter_process_states, snapshot->fighter_count);
    rollback_capture_gobj_processes_all(snapshot->item_gobjs, snapshot->item_process_states, snapshot->item_count);
    rollback_capture_gobj_processes_all(snapshot->weapon_gobjs, snapshot->weapon_process_states, snapshot->weapon_count);

    if (!rollback_capture_fighter_dobjs(snapshot)) {
        return false;
    }
    rollback_capture_object_dobj_trees(snapshot->item_gobjs, snapshot->item_count, snapshot->item_dobj_counts, snapshot->item_dobjs, snapshot->item_dobj_states, snapshot->item_dobj_extra_states);
    rollback_capture_object_dobj_trees(snapshot->weapon_gobjs, snapshot->weapon_count, snapshot->weapon_dobj_counts, snapshot->weapon_dobjs, snapshot->weapon_dobj_states, snapshot->weapon_dobj_extra_states);

    return rollback_validate_snapshot(snapshot);
}

bool rollback_load_state(const RollbackSnapshot* snapshot)
{
    if (!rollback_validate_snapshot(snapshot) || gSCManagerBattleState == nullptr) {
        return false;
    }

    rollback_restore_allocator_state(&snapshot->allocators);
    rollback_prune_extra_objects(nGCCommonLinkIDWeapon, snapshot->weapon_gobjs, snapshot->weapon_count, wpMainDestroyWeapon);
    rollback_prune_extra_objects(nGCCommonLinkIDItem, snapshot->item_gobjs, snapshot->item_count, itMainDestroyItem);

    if (!rollback_matches_object_list(nGCCommonLinkIDFighter, snapshot->fighter_gobjs, snapshot->fighter_count) ||
        !rollback_matches_object_list(nGCCommonLinkIDItem, snapshot->item_gobjs, snapshot->item_count) ||
        !rollback_matches_object_list(nGCCommonLinkIDWeapon, snapshot->weapon_gobjs, snapshot->weapon_count)) {
        return false;
    }

    syUtilsSetRandomSeed(snapshot->random_seed);
    *gSCManagerBattleState = snapshot->battle_state;
    memcpy(sSYControllerDescs, snapshot->controller_descs, sizeof(snapshot->controller_descs));
    memcpy(sSYControllerData, snapshot->controller_data, sizeof(snapshot->controller_data));
    memcpy(gSYControllerDevices, snapshot->controller_devices, sizeof(snapshot->controller_devices));
    memcpy(gSYControllerDeviceStatuses, snapshot->controller_device_statuses, sizeof(snapshot->controller_device_statuses));
    gSYControllerMain = snapshot->controller_main;
    gSYControllerConnectedNum = snapshot->controller_connected_num;
    sSYControllerIsUpdateData = snapshot->controller_is_update_data;
    gFTManagerPlayersNum = snapshot->ft_manager_players_num;
    gFTManagerMotionCount = snapshot->ft_manager_motion_count;
    gFTManagerStatUpdateCount = snapshot->ft_manager_stat_update_count;
    memcpy(gFTMainIsDamageDetect, snapshot->ft_main_is_damage_detect, sizeof(snapshot->ft_main_is_damage_detect));
    memcpy(gFTMainIsAttackDetect, snapshot->ft_main_is_attack_detect, sizeof(snapshot->ft_main_is_attack_detect));
    sFTMainHitLogID = snapshot->ft_main_hit_log_id;
    memcpy(sFTMainHitLogs, snapshot->ft_main_hit_logs, sizeof(snapshot->ft_main_hit_logs));

    return rollback_restore_gobjs(snapshot->fighter_gobjs, snapshot->fighter_gobj_states, snapshot->fighter_count) &&
           rollback_restore_gobjs(snapshot->item_gobjs, snapshot->item_gobj_states, snapshot->item_count) &&
           rollback_restore_gobjs(snapshot->weapon_gobjs, snapshot->weapon_gobj_states, snapshot->weapon_count) &&
           rollback_restore_gobj_processes_all(snapshot->fighter_process_states, snapshot->fighter_count) &&
           rollback_restore_gobj_processes_all(snapshot->item_process_states, snapshot->item_count) &&
           rollback_restore_gobj_processes_all(snapshot->weapon_process_states, snapshot->weapon_count) &&
           rollback_restore_objects(
               nGCCommonLinkIDFighter,
               snapshot->fighter_gobjs,
               snapshot->fighters,
               snapshot->fighter_count,
               [](GObj* fighter_gobj) { return ftGetStruct(fighter_gobj); }) &&
           rollback_restore_objects(
               nGCCommonLinkIDItem,
               snapshot->item_gobjs,
               snapshot->items,
               snapshot->item_count,
               [](GObj* item_gobj) { return itGetStruct(item_gobj); }) &&
           rollback_restore_objects(
               nGCCommonLinkIDWeapon,
               snapshot->weapon_gobjs,
               snapshot->weapons,
               snapshot->weapon_count,
               [](GObj* weapon_gobj) { return wpGetStruct(weapon_gobj); }) &&
           rollback_restore_fighter_dobjs(snapshot) &&
           rollback_restore_object_dobj_trees(snapshot->item_dobj_counts, snapshot->item_dobjs, snapshot->item_dobj_states, snapshot->item_dobj_extra_states, snapshot->item_count) &&
           rollback_restore_object_dobj_trees(snapshot->weapon_dobj_counts, snapshot->weapon_dobjs, snapshot->weapon_dobj_states, snapshot->weapon_dobj_extra_states, snapshot->weapon_count);
}

bool rollback_validate_snapshot(const RollbackSnapshot* snapshot)
{
    if (snapshot == nullptr) {
        return false;
    }
    if (snapshot->fighter_count > kRollbackMaxFighters ||
        snapshot->item_count > kRollbackMaxItems ||
        snapshot->weapon_count > kRollbackMaxWeapons) {
        return false;
    }
    if (snapshot->fighter_count == 0) {
        return false;
    }

    for (std::uint32_t object_index = 0; object_index < snapshot->fighter_count; object_index++) {
        if (snapshot->fighter_gobjs[object_index] == nullptr) {
            return false;
        }
        if (snapshot->fighter_joint_counts[object_index] > kRollbackMaxFighterDObjs) {
            return false;
        }
    }
    for (std::uint32_t object_index = 0; object_index < snapshot->item_count; object_index++) {
        if (snapshot->item_gobjs[object_index] == nullptr) {
            return false;
        }
    }
    for (std::uint32_t object_index = 0; object_index < snapshot->weapon_count; object_index++) {
        if (snapshot->weapon_gobjs[object_index] == nullptr) {
            return false;
        }
    }
    return true;
}

bool rollback_hash_state_parts(std::uint32_t frame, RollbackStateHashParts* out_parts)
{
    if (out_parts == nullptr) {
        return false;
    }

    memset(out_parts, 0, sizeof(*out_parts));

    static RollbackSnapshot snapshot;
    memset(&snapshot, 0, sizeof(snapshot));
    if (!rollback_save_state(frame, &snapshot)) {
        return false;
    }

    struct HashBattlePlayer {
        std::uint8_t pkind;
        std::uint8_t fkind;
        std::uint8_t player;
        std::int8_t stock_count;
        std::int32_t falls;
        std::int32_t score;
        std::int32_t total_damage_all;
        std::int32_t stock_damage_all;
    };

    struct HashBattleState {
        std::uint32_t frame_number;
        std::int32_t random_seed;
        std::uint8_t game_type;
        std::uint8_t gkind;
        std::uint8_t game_rules;
        std::uint8_t game_status;
        std::uint32_t time_remain;
        std::uint32_t time_passed;
        std::uint32_t fighter_count;
        std::uint32_t item_count;
        std::uint32_t weapon_count;
        HashBattlePlayer players[GMCOMMON_PLAYERS_MAX];
    };

    struct HashFighterState {
        std::int32_t fkind;
        std::int32_t pkind;
        std::uint8_t player;
        std::uint8_t team;
        std::int8_t stock_count;
        std::uint8_t jumps_used;
        std::int32_t status_id;
        std::int32_t motion_id;
        std::uint32_t status_total_tics;
        std::int32_t percent_damage;
        std::int32_t shield_health;
        std::uint32_t hitlag_tics;
        std::int32_t lr;
        std::int32_t ga;
        Vec3f translate;
        Vec3f vel_air;
        Vec3f vel_damage_air;
        Vec3f vel_ground;
        float vel_damage_ground;
        FTPlayerInput player_input;
        std::uint16_t motion_count;
        std::uint32_t motion_attack_id;
    };

    HashBattleState battle_hash{};

    battle_hash.frame_number = snapshot.frame_number;
    battle_hash.random_seed = 0;
    battle_hash.game_type = snapshot.battle_state.game_type;
    battle_hash.gkind = snapshot.battle_state.gkind;
    battle_hash.game_rules = snapshot.battle_state.game_rules;
    battle_hash.game_status = snapshot.battle_state.game_status;
    battle_hash.time_remain = snapshot.battle_state.time_remain;
    battle_hash.time_passed = snapshot.battle_state.time_passed;
    battle_hash.fighter_count = snapshot.fighter_count;
    battle_hash.item_count = snapshot.item_count;
    battle_hash.weapon_count = snapshot.weapon_count;

    for (std::uint32_t player = 0; player < GMCOMMON_PLAYERS_MAX; player++) {
        battle_hash.players[player].pkind = snapshot.battle_state.players[player].pkind;
        battle_hash.players[player].fkind = snapshot.battle_state.players[player].fkind;
        battle_hash.players[player].player = snapshot.battle_state.players[player].player;
        battle_hash.players[player].stock_count = snapshot.battle_state.players[player].stock_count;
        battle_hash.players[player].falls = snapshot.battle_state.players[player].falls;
        battle_hash.players[player].score = snapshot.battle_state.players[player].score;
        battle_hash.players[player].total_damage_all = snapshot.battle_state.players[player].total_damage_all;
        battle_hash.players[player].stock_damage_all = snapshot.battle_state.players[player].stock_damage_all;
    }

    out_parts->battle = rollback_fnv1a(&battle_hash, sizeof(battle_hash), kRollbackHashOffset);
    out_parts->fighter_count = snapshot.fighter_count;
    out_parts->item_count = snapshot.item_count;
    out_parts->weapon_count = snapshot.weapon_count;

    std::uint64_t hash = rollback_fnv1a(&out_parts->battle, sizeof(out_parts->battle), kRollbackHashOffset);

    for (std::uint32_t object_index = 0; object_index < snapshot.fighter_count; object_index++) {
        const FTStruct& fighter = snapshot.fighters[object_index];
        HashFighterState fighter_hash{};

        fighter_hash.fkind = fighter.fkind;
        fighter_hash.pkind = fighter.pkind;
        fighter_hash.player = fighter.player;
        fighter_hash.team = fighter.team;
        fighter_hash.stock_count = fighter.stock_count;
        fighter_hash.jumps_used = fighter.jumps_used;
        fighter_hash.status_id = fighter.status_id;
        fighter_hash.motion_id = fighter.motion_id;
        fighter_hash.status_total_tics = fighter.status_total_tics;
        fighter_hash.percent_damage = fighter.percent_damage;
        fighter_hash.shield_health = fighter.shield_health;
        fighter_hash.hitlag_tics = fighter.hitlag_tics;
        fighter_hash.lr = fighter.lr;
        fighter_hash.ga = fighter.ga;
        fighter_hash.vel_air = fighter.physics.vel_air;
        fighter_hash.vel_damage_air = fighter.physics.vel_damage_air;
        fighter_hash.vel_ground = fighter.physics.vel_ground;
        fighter_hash.vel_damage_ground = fighter.physics.vel_damage_ground;
        fighter_hash.player_input = fighter.input.pl;
        fighter_hash.motion_count = fighter.motion_count;
        fighter_hash.motion_attack_id = fighter.motion_attack_id;

        if (fighter.coll_data.p_translate != nullptr) {
            fighter_hash.translate = *fighter.coll_data.p_translate;
        }

        out_parts->fighters[object_index] = rollback_fnv1a(&fighter_hash, sizeof(fighter_hash), kRollbackHashOffset);
        hash = rollback_fnv1a(&out_parts->fighters[object_index], sizeof(out_parts->fighters[object_index]), hash);
    }

    out_parts->state = hash;
    return true;
}

bool rollback_hash_state(std::uint32_t frame, std::uint64_t* out_hash)
{
    if (out_hash == nullptr) {
        return false;
    }

    RollbackStateHashParts parts{};
    if (!rollback_hash_state_parts(frame, &parts)) {
        return false;
    }

    *out_hash = parts.state;
    return true;
}

bool rollback_trace_state(std::uint32_t frame, RollbackStateTrace* out_trace)
{
    if (out_trace == nullptr) {
        return false;
    }

    memset(out_trace, 0, sizeof(*out_trace));

    static RollbackSnapshot snapshot;
    memset(&snapshot, 0, sizeof(snapshot));
    if (!rollback_save_state(frame, &snapshot)) {
        return false;
    }

    out_trace->frame_number = snapshot.frame_number;
    out_trace->random_seed = snapshot.random_seed;
    out_trace->game_status = snapshot.battle_state.game_status;
    out_trace->time_remain = snapshot.battle_state.time_remain;
    out_trace->time_passed = snapshot.battle_state.time_passed;
    out_trace->fighter_count = snapshot.fighter_count;

    for (std::uint32_t object_index = 0; object_index < snapshot.fighter_count && object_index < kRollbackMaxFighters; object_index++) {
        const FTStruct& fighter = snapshot.fighters[object_index];
        RollbackFighterTrace& trace = out_trace->fighters[object_index];

        trace.fkind = fighter.fkind;
        trace.pkind = fighter.pkind;
        trace.player = fighter.player;
        trace.stock_count = fighter.stock_count;
        trace.status_id = fighter.status_id;
        trace.motion_id = fighter.motion_id;
        trace.status_total_tics = fighter.status_total_tics;
        trace.percent_damage = fighter.percent_damage;
        trace.hitlag_tics = fighter.hitlag_tics;
        trace.lr = fighter.lr;
        trace.ga = fighter.ga;
        trace.vel_air[0] = fighter.physics.vel_air.x;
        trace.vel_air[1] = fighter.physics.vel_air.y;
        trace.vel_air[2] = fighter.physics.vel_air.z;
        trace.vel_ground[0] = fighter.physics.vel_ground.x;
        trace.vel_ground[1] = fighter.physics.vel_ground.y;
        trace.vel_ground[2] = fighter.physics.vel_ground.z;
        trace.vel_damage_ground = fighter.physics.vel_damage_ground;
        trace.button_hold = fighter.input.pl.button_hold;
        trace.button_tap = fighter.input.pl.button_tap;
        trace.button_release = fighter.input.pl.button_release;
        trace.stick_x = fighter.input.pl.stick_range.x;
        trace.stick_y = fighter.input.pl.stick_range.y;
        trace.stick_prev_x = fighter.input.pl.stick_prev.x;
        trace.stick_prev_y = fighter.input.pl.stick_prev.y;

        if (fighter.coll_data.p_translate != nullptr) {
            trace.translate[0] = fighter.coll_data.p_translate->x;
            trace.translate[1] = fighter.coll_data.p_translate->y;
            trace.translate[2] = fighter.coll_data.p_translate->z;
        }
        if (object_index < snapshot.fighter_count && snapshot.fighter_gobjs[object_index] != nullptr) {
            GObj* fighter_gobj = snapshot.fighter_gobjs[object_index];
            trace.gobj_anim_frame = fighter_gobj->anim_frame;

            if (fighter_gobj->obj_kind == nGCCommonAppendDObj && fighter_gobj->obj != nullptr) {
                DObj* root_dobj = DObjGetStruct(fighter_gobj);
                trace.root_anim_wait = root_dobj->anim_wait;
                trace.root_anim_speed = root_dobj->anim_speed;
                trace.root_anim_frame = root_dobj->anim_frame;
            }
        }
    }

    return true;
}

std::size_t rollback_get_snapshot_size()
{
    return sizeof(RollbackSnapshot);
}
