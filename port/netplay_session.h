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

struct NetplayNetworkSimConfig {
    std::uint32_t base_delay_ms;
    std::uint32_t jitter_ms;
    std::uint32_t loss_percent;
};

bool NetplayStartHost(std::uint32_t character,
                      std::uint32_t stocks,
                      std::uint32_t port,
                      std::uint32_t frame_delay,
                      NetplayNetworkSimConfig net_sim);
bool NetplayStartJoin(const char* ip,
                      std::uint32_t port,
                      std::uint32_t character,
                      std::uint32_t frame_delay,
                      NetplayNetworkSimConfig net_sim);
void NetplayStopSession();
bool NetplayConsumeStart(NetplayStartInfo* out_start);
void NetplaySubmitLocalPad(std::uint32_t frame, std::uint32_t player_index, const void* pad, std::size_t pad_size);
void NetplaySubmitStateHash(std::uint32_t frame,
                            std::uint64_t state_hash,
                            std::uint64_t battle_hash,
                            std::uint64_t p0_hash,
                            std::uint64_t p1_hash);
bool NetplayGetRemotePad(std::uint32_t frame, std::uint32_t player_index, void* out_pad, std::size_t pad_size);
bool NetplayGetLatestRemoteFrame(std::uint32_t player_index, std::uint32_t* out_frame);
void NetplayMarkPredictedPad(std::uint32_t frame, std::uint32_t player_index, const void* pad, std::size_t pad_size);
bool NetplayConsumeMispredictFrame(std::uint32_t* out_frame);
void NetplayDebugLog(const char* fmt, ...);
const char* NetplayGetStatus();
std::uint32_t NetplayGetBoundPort();
bool NetplayGetLastPingMs(std::uint32_t* out_ping_ms);
bool NetplayIsBusy();
bool NetplayIsMatchActive();

} // namespace ssb64
