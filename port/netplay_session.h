#pragma once

#include <cstdint>

namespace ssb64 {

struct NetplayStartInfo {
    std::uint32_t p1_character;
    std::uint32_t p2_character;
    std::uint32_t stocks;
    std::uint32_t frame_delay;
    std::uint32_t local_player_index;
};

bool NetplayStartHost(std::uint32_t character, std::uint32_t stocks, std::uint32_t frame_delay);
bool NetplayStartJoin(const char* ip, std::uint32_t port, std::uint32_t character, std::uint32_t frame_delay);
void NetplayStopSession();
bool NetplayConsumeStart(NetplayStartInfo* out_start);
const char* NetplayGetStatus();
std::uint32_t NetplayGetBoundPort();
bool NetplayIsBusy();

} // namespace ssb64
