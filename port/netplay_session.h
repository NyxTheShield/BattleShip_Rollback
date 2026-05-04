#pragma once

#include <cstdint>
#include <cstddef>

namespace ssb64 {

struct NetplayStartInfo {
    std::uint32_t p1_character;
    std::uint32_t p2_character;
    std::uint32_t stocks;
    std::uint32_t frame_delay;
    std::uint32_t local_player_index;
};

bool NetplayStartHost(std::uint32_t character,
                      std::uint32_t stocks,
                      std::uint32_t port,
                      std::uint32_t frame_delay);
bool NetplayStartHostTraversal(std::uint32_t character,
                               std::uint32_t stocks,
                               std::uint32_t port,
                               std::uint32_t frame_delay);
bool NetplayStartJoin(const char* ip,
                      std::uint32_t port,
                      std::uint32_t character,
                      std::uint32_t frame_delay);
bool NetplayStartJoinTraversal(const char* code,
                               std::uint32_t port,
                               std::uint32_t character,
                               std::uint32_t frame_delay);
void NetplayStopSession();
bool NetplayConsumeStart(NetplayStartInfo* out_start);
void NetplaySubmitLocalPad(std::uint32_t frame,
                           std::uint32_t player_index,
                           const void* pad,
                           std::size_t pad_size,
                           std::uint32_t local_clock_frame);
void NetplayResendLocalPads(std::uint32_t player_index, std::uint32_t local_clock_frame);
bool NetplayGetLocalPad(std::uint32_t frame, std::uint32_t player_index, void* out_pad, std::size_t pad_size);
void NetplaySubmitStateHash(std::uint32_t frame,
                            std::uint64_t state_hash,
                            std::uint64_t battle_hash,
                            std::uint64_t p0_hash,
                            std::uint64_t p1_hash);
bool NetplayGetRemotePad(std::uint32_t frame, std::uint32_t player_index, void* out_pad, std::size_t pad_size);
bool NetplayGetLatestRemoteFrame(std::uint32_t player_index, std::uint32_t* out_frame);
bool NetplayGetRemoteClockFrame(std::uint32_t player_index, std::uint32_t* out_frame);
bool NetplayGetRemoteFrameAdvantage(std::uint32_t player_index, std::int32_t* out_advantage);
void NetplayMarkPredictedPad(std::uint32_t frame, std::uint32_t player_index, const void* pad, std::size_t pad_size);
bool NetplayConsumeMispredictFrame(std::uint32_t* out_frame);
void NetplayDebugLog(const char* fmt, ...);
const char* NetplayGetStatus();
const char* NetplayGetTraversalCode();
std::uint32_t NetplayGetBoundPort();
bool NetplayGetLastPingMs(std::uint32_t* out_ping_ms);
bool NetplayIsBusy();
bool NetplayIsMatchActive();

} // namespace ssb64
