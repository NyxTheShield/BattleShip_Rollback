#include "netplay_session.h"

#include "port_log.h"

#include <atomic>
#include <algorithm>
#include <chrono>
#include <cerrno>
#include <cstddef>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
using SocketHandle = SOCKET;
static constexpr SocketHandle kInvalidSocket = INVALID_SOCKET;
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
using SocketHandle = int;
static constexpr SocketHandle kInvalidSocket = -1;
#endif

namespace ssb64 {
namespace {

constexpr std::uint32_t kDefaultNetplayPorts[] = {7777, 7778, 7779, 7780};
constexpr std::uint32_t kNetplayMagic = 0x42534E50u;
constexpr std::uint32_t kNetplayStartDelayMs = 500;
constexpr std::uint32_t kTraversalStartDelayMs = 3000;
constexpr std::uint32_t kNetplayReceiveTimeoutMs = 1;
constexpr const char* kTraversalHost = "nat.smash64.net";
constexpr std::uint32_t kTraversalPort = 6364;
constexpr const char* kTraversalProtocol = "N02TRAV1";
constexpr std::size_t kNetplayInputHistory = 2048;
constexpr std::size_t kNetplayMaxPadBytes = 64;
constexpr std::uint32_t kNetplayMaxPendingInputFrames = 512;
constexpr std::uint32_t kNetplayMaxInputsPerPacketBurst = 64;
constexpr std::uint32_t kNetplayOldestInputBurstCount = kNetplayMaxInputsPerPacketBurst / 2;
constexpr std::uint32_t kNetplayNoAckFrame = UINT32_MAX;
constexpr std::size_t kNetplayHashHistory = 512;
constexpr bool kNetplayVerboseInputLog = false;
constexpr std::size_t kNetplayMaxPacketBytes = 256;

#pragma pack(push, 1)
struct NetplayInputPacket {
    char tag[4];
    std::uint32_t magic;
    std::uint32_t frame;
    std::uint32_t player_index;
    std::uint32_t pad_size;
    std::uint8_t pad[kNetplayMaxPadBytes];
    std::uint32_t clock_frame;
    std::uint32_t ack_frame;
    std::int32_t frame_advantage;
};
#pragma pack(pop)

struct NetplayInputSlot {
    bool has_actual;
    bool has_prediction;
    std::uint32_t frame;
    std::uint32_t pad_size;
    std::uint8_t actual[kNetplayMaxPadBytes];
    std::uint8_t predicted[kNetplayMaxPadBytes];
};

struct NetplayLocalInputSlot {
    bool has_input;
    std::uint32_t frame;
    std::uint32_t pad_size;
    std::uint8_t pad[kNetplayMaxPadBytes];
};

struct NetplayHashPacket {
    char tag[4];
    std::uint32_t magic;
    std::uint32_t frame;
    std::uint64_t state_hash;
    std::uint64_t battle_hash;
    std::uint64_t p0_hash;
    std::uint64_t p1_hash;
};

struct NetplayHashSlot {
    bool has_local;
    bool has_remote;
    std::uint32_t frame;
    std::uint64_t local_state;
    std::uint64_t local_battle;
    std::uint64_t local_p0;
    std::uint64_t local_p1;
    std::uint64_t remote_state;
    std::uint64_t remote_battle;
    std::uint64_t remote_p0;
    std::uint64_t remote_p1;
};

std::mutex sNetplayMutex;
std::mutex sNetplaySocketMutex;
std::mutex sNetplayDebugMutex;
std::thread sNetplayThread;
std::atomic_bool sNetplayStop{false};
std::string sNetplayStatus = "Idle";
std::string sNetplayDebugRole = "netplay";
std::string sNetplayTraversalCode;
std::uint32_t sNetplayBoundPort = kDefaultNetplayPorts[0];
bool sNetplayPendingStart = false;
bool sNetplayMatchActive = false;
bool sNetplayPeerValid = false;
bool sNetplayHasMispredict = false;
bool sNetplayLoggedFirstHashMismatch = false;
bool sNetplayHasLatestRemoteFrame[2]{};
bool sNetplayHasContiguousRemoteFrame[2]{};
bool sNetplayHasRemoteClockFrame[2]{};
bool sNetplayHasRemoteFrameAdvantage[2]{};
bool sNetplayLastPingValid = false;
bool sNetplayHasLocalAckFrame[2]{};
std::uint32_t sNetplayMispredictFrame = 0;
std::uint32_t sNetplayLatestRemoteFrame[2]{};
std::uint32_t sNetplayContiguousRemoteFrame[2]{};
std::uint32_t sNetplayRemoteClockFrame[2]{};
std::int32_t sNetplayRemoteFrameAdvantage[2]{};
std::uint32_t sNetplayLastPingMs = 0;
std::uint32_t sNetplayLocalAckFrame[2]{};
NetplayStartInfo sNetplayStart{};
SocketHandle sNetplaySocket = kInvalidSocket;
sockaddr_in sNetplayPeer{};
NetplayInputSlot sNetplayInputs[2][kNetplayInputHistory]{};
NetplayLocalInputSlot sNetplayLocalInputs[2][kNetplayInputHistory]{};
NetplayHashSlot sNetplayHashes[kNetplayHashHistory]{};

struct TraversalHostState {
    bool enabled = false;
    bool has_session = false;
    std::string code;
    std::string token;
    std::string live_token;
    sockaddr_in server_address{};
    sockaddr_in peer_address{};
    bool has_peer = false;
    std::chrono::steady_clock::time_point next_keepalive{};
    std::chrono::steady_clock::time_point next_punch{};
    std::chrono::steady_clock::time_point peer_deadline{};
};

struct TraversalJoinState {
    bool enabled = false;
    std::string code;
    std::string token;
    sockaddr_in host_address{};
    bool has_host = false;
    std::chrono::steady_clock::time_point next_join{};
    std::chrono::steady_clock::time_point next_punch{};
    std::chrono::steady_clock::time_point deadline{};
};

std::filesystem::path ExeDirectory()
{
#ifdef _WIN32
    char path[MAX_PATH]{};
    const DWORD length = GetModuleFileNameA(nullptr, path, static_cast<DWORD>(sizeof(path)));
    if (length > 0 && length < sizeof(path)) {
        return std::filesystem::path(path).parent_path();
    }
#endif
    return std::filesystem::current_path();
}

std::filesystem::path NetplayDebugPath()
{
    return ExeDirectory() / ("netplay_session_" + sNetplayDebugRole + ".log");
}

std::uint32_t PadHash(const void* pad, std::size_t pad_size)
{
    const auto* bytes = static_cast<const std::uint8_t*>(pad);
    std::uint32_t hash = 2166136261u;
    for (std::size_t index = 0; index < pad_size; index++) {
        hash ^= bytes[index];
        hash *= 16777619u;
    }
    return hash;
}

std::uint32_t PadHead(const void* pad, std::size_t pad_size)
{
    std::uint32_t head = 0;
    std::memcpy(&head, pad, std::min<std::size_t>(pad_size, sizeof(head)));
    return head;
}

std::uint64_t HostToNetwork64(std::uint64_t value)
{
    const std::uint32_t high = htonl(static_cast<std::uint32_t>(value >> 32));
    const std::uint32_t low = htonl(static_cast<std::uint32_t>(value & 0xffffffffull));
    return (static_cast<std::uint64_t>(low) << 32) | high;
}

std::uint64_t NetworkToHost64(std::uint64_t value)
{
    return HostToNetwork64(value);
}

void ResetNetplayDebugLog(const char* role)
{
    std::lock_guard<std::mutex> lock(sNetplayDebugMutex);
    sNetplayDebugRole = (role != nullptr) ? role : "netplay";
    std::ofstream log(NetplayDebugPath(), std::ios::binary | std::ios::trunc);
    log << "INIT role=" << sNetplayDebugRole << "\n";
}

void DebugLogLine(const char* fmt, va_list args)
{
    char line[512]{};
    std::vsnprintf(line, sizeof(line), fmt, args);

    std::lock_guard<std::mutex> lock(sNetplayDebugMutex);
    std::ofstream log(NetplayDebugPath(), std::ios::binary | std::ios::app);
    log << line;
}

void SetStatus(const std::string& status)
{
    std::lock_guard<std::mutex> lock(sNetplayMutex);
    sNetplayStatus = status;
}

void SetPendingStart(const NetplayStartInfo& start)
{
    std::lock_guard<std::mutex> lock(sNetplayMutex);
    sNetplayStart = start;
    sNetplayPendingStart = true;
    sNetplayMatchActive = true;
}

void SetBoundPort(std::uint32_t port)
{
    std::lock_guard<std::mutex> lock(sNetplayMutex);
    sNetplayBoundPort = port;
}

void SetLastPing(std::uint32_t ping_ms, bool valid)
{
    std::lock_guard<std::mutex> lock(sNetplayMutex);
    sNetplayLastPingMs = ping_ms;
    sNetplayLastPingValid = valid;
}

void SetTraversalCode(const std::string& code)
{
    std::lock_guard<std::mutex> lock(sNetplayMutex);
    sNetplayTraversalCode = code;
}

std::uint32_t ClampCharacter(std::uint32_t character)
{
    if (character < 1) {
        return 1;
    }
    if (character > 12) {
        return 12;
    }
    return character;
}

std::uint32_t ClampStocks(std::uint32_t stocks)
{
    if (stocks < 1) {
        return 1;
    }
    if (stocks > 99) {
        return 99;
    }
    return stocks;
}

std::uint32_t ClampDelay(std::uint32_t frame_delay)
{
    return (frame_delay > 30) ? 30 : frame_delay;
}

bool InitSockets()
{
#ifdef _WIN32
    WSADATA data{};
    return WSAStartup(MAKEWORD(2, 2), &data) == 0;
#else
    return true;
#endif
}

void ShutdownSockets()
{
#ifdef _WIN32
    WSACleanup();
#endif
}

void CloseSocket(SocketHandle socket)
{
    if (socket == kInvalidSocket) {
        return;
    }
#ifdef _WIN32
    closesocket(socket);
#else
    close(socket);
#endif
}

bool SetReceiveTimeout(SocketHandle socket, std::uint32_t milliseconds)
{
#ifdef _WIN32
    DWORD timeout = milliseconds;
    return setsockopt(socket, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeout), sizeof(timeout)) == 0;
#else
    timeval timeout{};
    timeout.tv_sec = static_cast<long>(milliseconds / 1000);
    timeout.tv_usec = static_cast<long>((milliseconds % 1000) * 1000);
    return setsockopt(socket, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) == 0;
#endif
}

int LastSocketError()
{
#ifdef _WIN32
    return WSAGetLastError();
#else
    return errno;
#endif
}

SocketHandle MakeUdpSocket()
{
    SocketHandle socket_handle = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (socket_handle != kInvalidSocket) {
        SetReceiveTimeout(socket_handle, kNetplayReceiveTimeoutMs);
    }
    return socket_handle;
}

bool ResolveIPv4(const char* host, std::uint32_t port, sockaddr_in* out_address)
{
    if (host == nullptr || out_address == nullptr) {
        return false;
    }

    sockaddr_in parsed{};
    parsed.sin_family = AF_INET;
    parsed.sin_port = htons(static_cast<unsigned short>(port));
    if (inet_pton(AF_INET, host, &parsed.sin_addr) == 1) {
        *out_address = parsed;
        return true;
    }

    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    addrinfo* result = nullptr;
    const std::string port_string = std::to_string(port);
    if (getaddrinfo(host, port_string.c_str(), &hints, &result) != 0 || result == nullptr) {
        return false;
    }

    *out_address = *reinterpret_cast<sockaddr_in*>(result->ai_addr);
    freeaddrinfo(result);
    return true;
}

std::string NormalizeTraversalCode(const std::string& input)
{
    std::string compact;
    compact.reserve(input.size());
    for (char character : input) {
        if (character == ' ' || character == '\t' || character == '\r' || character == '\n') {
            continue;
        }
        if (character >= 'a' && character <= 'z') {
            character = static_cast<char>(character - 'a' + 'A');
        }
        compact.push_back(character);
    }

    if (compact.find('@') != std::string::npos) {
        return compact;
    }

    std::size_t prefix_length = 0;
    while (prefix_length < compact.size() &&
           ((compact[prefix_length] >= 'A' && compact[prefix_length] <= 'Z'))) {
        prefix_length++;
    }
    if (prefix_length >= 3 && prefix_length < compact.size()) {
        char separator = compact[prefix_length];
        if (separator == '-' || separator == '_' || separator == '#') {
            compact[prefix_length] = '@';
        } else if (separator >= '0' && separator <= '9') {
            compact.insert(prefix_length, 1, '@');
        }
    }
    return compact;
}

void FormatAddress(const sockaddr_in& address, char* out_text, std::size_t out_size);

bool SendTraversalPacket(SocketHandle socket_handle, const sockaddr_in& address, const std::string& message)
{
    const int sent = sendto(socket_handle,
                            message.c_str(),
                            static_cast<int>(message.size()),
                            0,
                            reinterpret_cast<const sockaddr*>(&address),
                            sizeof(address));
    if (sent <= 0) {
        char endpoint[96]{};
        FormatAddress(address, endpoint, sizeof(endpoint));
        NetplayDebugLog("TS fail to=%s err=%d msg=%.48s\n", endpoint, LastSocketError(), message.c_str());
    }
    return sent > 0;
}

void SendTraversalPunch(SocketHandle socket_handle, const sockaddr_in& address, const std::string& token)
{
    if (token.empty()) {
        NetplayDebugLog("PX skip empty_token\n");
        return;
    }
    static std::uint32_t punch_log_count = 0;
    if (punch_log_count < 10 || (punch_log_count % 50) == 0) {
        char endpoint[96]{};
        FormatAddress(address, endpoint, sizeof(endpoint));
        NetplayDebugLog("PX to=%s n=%u\n", endpoint, punch_log_count);
    }
    punch_log_count++;
    const std::string message = std::string(kTraversalProtocol) + "|PUNCH|" + token;
    for (int index = 0; index < 10; index++) {
        SendTraversalPacket(socket_handle, address, message);
    }
}

void FormatAddress(const sockaddr_in& address, char* out_text, std::size_t out_size)
{
    if (out_text == nullptr || out_size == 0) {
        return;
    }
    char ip[64]{};
    inet_ntop(AF_INET, &address.sin_addr, ip, sizeof(ip));
    std::snprintf(out_text, out_size, "%s:%u", ip, ntohs(address.sin_port));
}

bool ParseTraversalEndpoint(char** parts, int part_count, int token_index, int ip_index, int port_index,
                            std::string* out_token, sockaddr_in* out_address)
{
    if (part_count <= port_index || out_token == nullptr || out_address == nullptr) {
        return false;
    }
    const int port = std::atoi(parts[port_index]);
    if (port <= 0 || port > 65535) {
        return false;
    }
    sockaddr_in address{};
    if (!ResolveIPv4(parts[ip_index], static_cast<std::uint32_t>(port), &address)) {
        return false;
    }
    *out_token = parts[token_index];
    *out_address = address;
    return true;
}

void LogPacketHex(const char* prefix, const std::uint8_t* bytes, int byte_count)
{
    char hex[128]{};
    int offset = 0;
    const int limit = std::min(byte_count, 24);
    for (int index = 0; index < limit && offset < static_cast<int>(sizeof(hex)); index++) {
        offset += std::snprintf(hex + offset, sizeof(hex) - offset, "%02x%s", bytes[index], index + 1 < limit ? " " : "");
    }
    NetplayDebugLog("%s n=%d hex=%s\n", prefix, byte_count, hex);
}

const char* FindTraversalPayload(const char* buffer, int byte_count)
{
    if (buffer == nullptr || byte_count <= 0) {
        return nullptr;
    }
    const std::size_t protocol_length = std::strlen(kTraversalProtocol);
    for (int offset = 0; offset + static_cast<int>(protocol_length) <= byte_count; offset++) {
        if (std::memcmp(buffer + offset, kTraversalProtocol, protocol_length) == 0) {
            return buffer + offset;
        }
    }
    return nullptr;
}

bool HandleTraversalPacket(const char* buffer,
                           int byte_count,
                           TraversalHostState* host_state,
                           TraversalJoinState* join_state,
                           SocketHandle socket_handle)
{
    const char* payload = FindTraversalPayload(buffer, byte_count);
    if (payload == nullptr) {
        return false;
    }

    char parse_buffer[256]{};
    const int payload_offset = static_cast<int>(payload - buffer);
    const int payload_size = std::min<int>(byte_count - payload_offset, static_cast<int>(sizeof(parse_buffer) - 1));
    std::memcpy(parse_buffer, payload, payload_size);
    parse_buffer[payload_size] = '\0';
    char* parts[8]{};
    int part_count = 0;
    parts[part_count++] = parse_buffer;
    for (char* cursor = parse_buffer; *cursor != '\0' && part_count < 8; cursor++) {
        if (*cursor == '|') {
            *cursor = '\0';
            parts[part_count++] = cursor + 1;
        }
    }
    if (part_count < 2) {
        return true;
    }

    const char* type = parts[1];
    if (host_state != nullptr && std::strcmp(type, "CLAIMOK") == 0 && part_count >= 4) {
        host_state->code = NormalizeTraversalCode(parts[2]);
        host_state->token = parts[3];
        SetTraversalCode(host_state->code);
        NetplayDebugLog("TC code=%s\n", host_state->code.c_str());
        SendTraversalPacket(socket_handle,
                            host_state->server_address,
                            std::string(kTraversalProtocol) + "|CLAIMACK|" + host_state->token);
        return true;
    }
    if (host_state != nullptr && std::strcmp(type, "HOSTOK") == 0 && part_count >= 6) {
        host_state->code = NormalizeTraversalCode(parts[2]);
        host_state->live_token = parts[3];
        host_state->has_session = true;
        host_state->next_keepalive = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        SetTraversalCode(host_state->code);
        SetStatus("Waiting for connection code " + host_state->code);
        NetplayDebugLog("TO code=%s\n", host_state->code.c_str());
        return true;
    }
    if (host_state != nullptr && std::strcmp(type, "PEER") == 0 && part_count >= 5) {
        std::string token;
        sockaddr_in peer_address{};
        if (ParseTraversalEndpoint(parts, part_count, 2, 3, 4, &token, &peer_address) &&
            (host_state->live_token.empty() || token == host_state->live_token)) {
            host_state->has_peer = true;
            host_state->peer_address = peer_address;
            host_state->peer_deadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
            host_state->next_punch = {};
                SendTraversalPunch(socket_handle, peer_address, token);
                NetplayDebugLog("TP peer_port=%u\n", ntohs(peer_address.sin_port));
        }
        return true;
    }
    if (join_state != nullptr && std::strcmp(type, "HOST") == 0 && part_count >= 5) {
        std::string token;
        sockaddr_in host_address{};
        if (ParseTraversalEndpoint(parts, part_count, 2, 3, 4, &token, &host_address)) {
            join_state->token = token;
            join_state->host_address = host_address;
            join_state->has_host = true;
            join_state->next_join = {};
            join_state->next_punch = {};
            SendTraversalPunch(socket_handle, host_address, token);
            char endpoint[96]{};
            FormatAddress(host_address, endpoint, sizeof(endpoint));
            NetplayDebugLog("TH host=%s\n", endpoint);
        }
        return true;
    }
    if (std::strcmp(type, "ERR") == 0 && part_count >= 3) {
        NetplayDebugLog("TE reason=%s\n", parts[2]);
        if (join_state != nullptr) {
            SetStatus(std::string("Traversal failed: ") + parts[2]);
        }
        return true;
    }
    if (std::strcmp(type, "PUNCH") == 0) {
        NetplayDebugLog("TU punch\n");
        return true;
    }
    return true;
}

NetplayInputSlot& InputSlot(std::uint32_t frame, std::uint32_t player_index)
{
    return sNetplayInputs[player_index % 2][frame % kNetplayInputHistory];
}

NetplayLocalInputSlot& LocalInputSlot(std::uint32_t frame, std::uint32_t player_index)
{
    return sNetplayLocalInputs[player_index % 2][frame % kNetplayInputHistory];
}

NetplayHashSlot& HashSlot(std::uint32_t frame)
{
    return sNetplayHashes[frame % kNetplayHashHistory];
}

NetplayInputPacket MakeInputPacket(std::uint32_t frame,
                                   std::uint32_t player_index,
                                   const void* pad,
                                   std::size_t pad_size,
                                   std::uint32_t local_clock_frame,
                                   std::uint32_t ack_frame,
                                   std::int32_t frame_advantage)
{
    NetplayInputPacket packet{};
    std::memcpy(packet.tag, "BNI1", 4);
    packet.magic = htonl(kNetplayMagic);
    packet.frame = htonl(frame);
    packet.player_index = htonl(player_index);
    packet.pad_size = htonl(static_cast<std::uint32_t>(std::min(pad_size, kNetplayMaxPadBytes)));
    std::memcpy(packet.pad, pad, std::min(pad_size, kNetplayMaxPadBytes));
    packet.clock_frame = htonl(local_clock_frame);
    packet.ack_frame = htonl(ack_frame);
    packet.frame_advantage = htonl(static_cast<std::uint32_t>(frame_advantage));
    return packet;
}

std::int32_t CalculateLocalFrameAdvantageLocked(std::uint32_t player_index, std::uint32_t local_clock_frame)
{
    const std::uint32_t remote_player_index = (player_index == 0) ? 1u : 0u;
    if (!sNetplayHasLatestRemoteFrame[remote_player_index]) {
        return 0;
    }

    const std::uint32_t ping_frames = sNetplayLastPingValid
        ? ((sNetplayLastPingMs * 60u) + 500u) / 1000u
        : 0u;
    const std::uint32_t estimated_remote_frame =
        sNetplayLatestRemoteFrame[remote_player_index] + ping_frames;

    return static_cast<std::int32_t>(estimated_remote_frame) -
           static_cast<std::int32_t>(local_clock_frame);
}

void RefreshContiguousRemoteFrameLocked(std::uint32_t player_index, std::uint32_t received_frame)
{
    player_index %= 2;
    if (!sNetplayHasContiguousRemoteFrame[player_index] && received_frame > 0) {
        sNetplayContiguousRemoteFrame[player_index] = received_frame - 1;
        sNetplayHasContiguousRemoteFrame[player_index] = true;
    }

    std::uint32_t next_frame = sNetplayHasContiguousRemoteFrame[player_index]
        ? (sNetplayContiguousRemoteFrame[player_index] + 1)
        : 0;

    for (std::size_t checked = 0; checked < kNetplayInputHistory; checked++) {
        const NetplayInputSlot& slot = InputSlot(next_frame, player_index);
        if (!slot.has_actual || slot.frame != next_frame) {
            break;
        }
        sNetplayContiguousRemoteFrame[player_index] = next_frame;
        sNetplayHasContiguousRemoteFrame[player_index] = true;
        next_frame++;
    }
}

void ClearInputHistory()
{
    std::lock_guard<std::mutex> lock(sNetplayMutex);
    std::memset(sNetplayInputs, 0, sizeof(sNetplayInputs));
    std::memset(sNetplayLocalInputs, 0, sizeof(sNetplayLocalInputs));
    std::memset(sNetplayHashes, 0, sizeof(sNetplayHashes));
    std::memset(sNetplayHasLatestRemoteFrame, 0, sizeof(sNetplayHasLatestRemoteFrame));
    std::memset(sNetplayLatestRemoteFrame, 0, sizeof(sNetplayLatestRemoteFrame));
    std::memset(sNetplayHasContiguousRemoteFrame, 0, sizeof(sNetplayHasContiguousRemoteFrame));
    std::memset(sNetplayContiguousRemoteFrame, 0, sizeof(sNetplayContiguousRemoteFrame));
    std::memset(sNetplayHasRemoteClockFrame, 0, sizeof(sNetplayHasRemoteClockFrame));
    std::memset(sNetplayRemoteClockFrame, 0, sizeof(sNetplayRemoteClockFrame));
    std::memset(sNetplayHasRemoteFrameAdvantage, 0, sizeof(sNetplayHasRemoteFrameAdvantage));
    std::memset(sNetplayRemoteFrameAdvantage, 0, sizeof(sNetplayRemoteFrameAdvantage));
    std::memset(sNetplayHasLocalAckFrame, 0, sizeof(sNetplayHasLocalAckFrame));
    std::memset(sNetplayLocalAckFrame, 0, sizeof(sNetplayLocalAckFrame));
    sNetplayHasMispredict = false;
    sNetplayMispredictFrame = 0;
    sNetplayLoggedFirstHashMismatch = false;
}

void PublishSocket(SocketHandle socket_handle, const sockaddr_in& peer_address)
{
    std::lock_guard<std::mutex> lock(sNetplaySocketMutex);
    sNetplaySocket = socket_handle;
    sNetplayPeer = peer_address;
    sNetplayPeerValid = true;
}

void ClearPublishedSocket(SocketHandle socket_handle)
{
    std::lock_guard<std::mutex> lock(sNetplaySocketMutex);
    if (sNetplaySocket == socket_handle) {
        sNetplaySocket = kInvalidSocket;
        sNetplayPeerValid = false;
    }
}

int SendInputPacketLocked(const NetplayInputPacket& packet, std::size_t packet_size)
{
    return sendto(sNetplaySocket,
                  reinterpret_cast<const char*>(&packet),
                  static_cast<int>(packet_size),
                  0,
                  reinterpret_cast<sockaddr*>(&sNetplayPeer),
                  sizeof(sNetplayPeer));
}

std::uint32_t OutgoingAckFrameLocked(std::uint32_t local_player_index)
{
    const std::uint32_t remote_player_index = (local_player_index == 0) ? 1u : 0u;
    if (!sNetplayHasContiguousRemoteFrame[remote_player_index]) {
        return kNetplayNoAckFrame;
    }
    return sNetplayContiguousRemoteFrame[remote_player_index];
}

void SendPendingLocalInputsLocked(std::uint32_t player_index,
                                  std::uint32_t local_clock_frame,
                                  std::uint32_t* out_sent_count,
                                  std::uint32_t* out_failed_count)
{
    player_index %= 2;
    std::uint32_t latest_local_frame = 0;
    bool has_latest_local_frame = false;
    std::uint32_t first_pending_frame = 0;
    std::uint32_t ack_frame = kNetplayNoAckFrame;
    std::int32_t frame_advantage = 0;

    {
        std::lock_guard<std::mutex> input_lock(sNetplayMutex);
        if (sNetplayHasLocalAckFrame[player_index]) {
            first_pending_frame = sNetplayLocalAckFrame[player_index] + 1;
        }
        ack_frame = OutgoingAckFrameLocked(player_index);
        frame_advantage = CalculateLocalFrameAdvantageLocked(player_index, local_clock_frame);

        for (std::size_t index = 0; index < kNetplayInputHistory; index++) {
            const NetplayLocalInputSlot& local_slot = sNetplayLocalInputs[player_index][index];
            if (!local_slot.has_input) {
                continue;
            }
            if (!has_latest_local_frame || local_slot.frame > latest_local_frame) {
                latest_local_frame = local_slot.frame;
                has_latest_local_frame = true;
            }
        }
    }

    if (!has_latest_local_frame) {
        return;
    }

    if (latest_local_frame >= kNetplayMaxPendingInputFrames &&
        first_pending_frame < latest_local_frame - kNetplayMaxPendingInputFrames + 1) {
        first_pending_frame = latest_local_frame - kNetplayMaxPendingInputFrames + 1;
    }

    std::uint32_t sent_count = 0;
    std::uint32_t failed_count = 0;
    auto send_pending_frame = [&](std::uint32_t frame) {
        if (sent_count + failed_count >= kNetplayMaxInputsPerPacketBurst) {
            return;
        }
        NetplayLocalInputSlot local_slot{};
        {
            std::lock_guard<std::mutex> input_lock(sNetplayMutex);
            const NetplayLocalInputSlot& stored_slot = LocalInputSlot(frame, player_index);
            if (!stored_slot.has_input || stored_slot.frame != frame) {
                return;
            }
            local_slot = stored_slot;
        }

        const NetplayInputPacket packet =
            MakeInputPacket(frame,
                            player_index,
                            local_slot.pad,
                            local_slot.pad_size,
                            local_clock_frame,
                            ack_frame,
                            frame_advantage);
        const int sent = SendInputPacketLocked(packet, sizeof(packet));
        if (sent > 0) {
            sent_count++;
        } else {
            failed_count++;
        }
    };

    std::uint32_t oldest_sent_or_checked = first_pending_frame;
    for (std::uint32_t frame = first_pending_frame;
         frame <= latest_local_frame && sent_count + failed_count < kNetplayOldestInputBurstCount;
         frame++) {
        oldest_sent_or_checked = frame;
        send_pending_frame(frame);
    }

    if (sent_count + failed_count < kNetplayMaxInputsPerPacketBurst &&
        latest_local_frame > oldest_sent_or_checked) {
        const std::uint32_t newest_budget = kNetplayMaxInputsPerPacketBurst - (sent_count + failed_count);
        std::uint32_t newest_start = first_pending_frame;
        if (latest_local_frame >= newest_budget - 1) {
            newest_start = latest_local_frame - newest_budget + 1;
        }
        newest_start = std::max(newest_start, oldest_sent_or_checked + 1);
        for (std::uint32_t frame = newest_start;
             frame <= latest_local_frame && sent_count + failed_count < kNetplayMaxInputsPerPacketBurst;
             frame++) {
            send_pending_frame(frame);
        }
    }

    if (out_sent_count != nullptr) {
        *out_sent_count = sent_count;
    }
    if (out_failed_count != nullptr) {
        *out_failed_count = failed_count;
    }
}

void StoreRemoteInput(const NetplayInputPacket& packet, std::size_t received_size = 0)
{
    const std::uint32_t frame = ntohl(packet.frame);
    const std::uint32_t player_index = ntohl(packet.player_index) % 2;
    const std::uint32_t pad_size = std::min<std::uint32_t>(ntohl(packet.pad_size), kNetplayMaxPadBytes);
    const bool has_clock_frame = received_size >= (offsetof(NetplayInputPacket, clock_frame) + sizeof(packet.clock_frame));
    const std::uint32_t clock_frame = has_clock_frame ? ntohl(packet.clock_frame) : frame;
    const bool has_ack_frame = received_size >= (offsetof(NetplayInputPacket, ack_frame) + sizeof(packet.ack_frame));
    const std::uint32_t ack_frame = has_ack_frame ? ntohl(packet.ack_frame) : 0;
    const bool has_frame_advantage =
        received_size >= (offsetof(NetplayInputPacket, frame_advantage) + sizeof(packet.frame_advantage));
    const std::int32_t frame_advantage =
        has_frame_advantage ? static_cast<std::int32_t>(ntohl(packet.frame_advantage)) : 0;
    const std::uint32_t ack_player_index = (player_index == 0) ? 1u : 0u;

    std::lock_guard<std::mutex> lock(sNetplayMutex);
    if (has_ack_frame && ack_frame != kNetplayNoAckFrame &&
        (!sNetplayHasLocalAckFrame[ack_player_index] || ack_frame > sNetplayLocalAckFrame[ack_player_index])) {
        sNetplayLocalAckFrame[ack_player_index] = ack_frame;
        sNetplayHasLocalAckFrame[ack_player_index] = true;
    }

    if (has_clock_frame &&
        (!sNetplayHasRemoteClockFrame[player_index] || clock_frame > sNetplayRemoteClockFrame[player_index])) {
        sNetplayRemoteClockFrame[player_index] = clock_frame;
        sNetplayHasRemoteClockFrame[player_index] = true;
    }
    if (has_frame_advantage) {
        sNetplayRemoteFrameAdvantage[player_index] = frame_advantage;
        sNetplayHasRemoteFrameAdvantage[player_index] = true;
    }

    NetplayInputSlot& slot = InputSlot(frame, player_index);
    const bool had_actual = slot.has_actual && slot.frame == frame;
    const bool duplicate_actual =
        had_actual &&
        slot.pad_size == pad_size &&
        std::memcmp(slot.actual, packet.pad, pad_size) == 0;
    if (duplicate_actual) {
        if (!sNetplayHasLatestRemoteFrame[player_index] || frame > sNetplayLatestRemoteFrame[player_index]) {
            sNetplayLatestRemoteFrame[player_index] = frame;
        }
        sNetplayHasLatestRemoteFrame[player_index] = true;
        RefreshContiguousRemoteFrameLocked(player_index, frame);
        if (kNetplayVerboseInputLog) {
            NetplayDebugLog("RD f=%u p=%u clk=%u ack=%s%u adv=%s%d h=%08x b=%08x\n",
                            frame,
                            player_index,
                            clock_frame,
                            has_ack_frame ? "" : "none/",
                            has_ack_frame ? ack_frame : 0,
                            has_frame_advantage ? "" : "none/",
                            has_frame_advantage ? frame_advantage : 0,
                            PadHash(packet.pad, pad_size),
                            PadHead(packet.pad, pad_size));
        }
        return;
    }

    const bool conflicting_actual = had_actual;
    const bool had_prediction = slot.has_prediction && slot.frame == frame;
    const bool mismatched_prediction =
        had_prediction &&
        (slot.pad_size != pad_size || std::memcmp(slot.predicted, packet.pad, pad_size) != 0);

    slot.has_actual = true;
    slot.has_prediction = false;
    slot.frame = frame;
    slot.pad_size = pad_size;
    std::memcpy(slot.actual, packet.pad, pad_size);
    if (!sNetplayHasLatestRemoteFrame[player_index] || frame > sNetplayLatestRemoteFrame[player_index]) {
        sNetplayLatestRemoteFrame[player_index] = frame;
    }
    sNetplayHasLatestRemoteFrame[player_index] = true;
    RefreshContiguousRemoteFrameLocked(player_index, frame);
    if (kNetplayVerboseInputLog || mismatched_prediction || conflicting_actual || (frame % 60) == 0) {
        NetplayDebugLog("R f=%u p=%u clk=%u ack=%s%u adv=%s%d cont=%s%u h=%08x b=%08x pred=%u mm=%u cf=%u\n",
                        frame,
                        player_index,
                        clock_frame,
                        has_ack_frame ? "" : "none/",
                        has_ack_frame ? ack_frame : 0,
                        has_frame_advantage ? "" : "none/",
                        has_frame_advantage ? frame_advantage : 0,
                        sNetplayHasContiguousRemoteFrame[player_index] ? "" : "none/",
                        sNetplayHasContiguousRemoteFrame[player_index] ? sNetplayContiguousRemoteFrame[player_index] : 0,
                        PadHash(packet.pad, pad_size),
                        PadHead(packet.pad, pad_size),
                        had_prediction ? 1 : 0,
                        mismatched_prediction ? 1 : 0,
                        conflicting_actual ? 1 : 0);
    }

    if (mismatched_prediction) {
        if (!sNetplayHasMispredict || frame < sNetplayMispredictFrame) {
            sNetplayMispredictFrame = frame;
        }
        sNetplayHasMispredict = true;
    }
}

void StoreRemoteHash(const NetplayHashPacket& packet)
{
    const std::uint32_t frame = ntohl(packet.frame);
    const std::uint64_t state_hash = NetworkToHost64(packet.state_hash);
    const std::uint64_t battle_hash = NetworkToHost64(packet.battle_hash);
    const std::uint64_t p0_hash = NetworkToHost64(packet.p0_hash);
    const std::uint64_t p1_hash = NetworkToHost64(packet.p1_hash);

    std::lock_guard<std::mutex> lock(sNetplayMutex);
    NetplayHashSlot& slot = HashSlot(frame);
    if (slot.frame != frame) {
        slot = {};
        slot.frame = frame;
    }
    slot.has_remote = true;
    slot.remote_state = state_hash;
    slot.remote_battle = battle_hash;
    slot.remote_p0 = p0_hash;
    slot.remote_p1 = p1_hash;

    const bool has_local = slot.has_local;
    const bool mismatch = has_local &&
        (slot.local_state != state_hash ||
         slot.local_battle != battle_hash ||
         slot.local_p0 != p0_hash ||
         slot.local_p1 != p1_hash);
    if (mismatch || (kNetplayVerboseInputLog && (has_local || (frame % 60) == 0))) {
        NetplayDebugLog("RH f=%u s=%016llx b=%016llx p0=%016llx p1=%016llx cmp=%u mm=%u ls=%016llx lb=%016llx lp0=%016llx lp1=%016llx\n",
                        frame,
                        static_cast<unsigned long long>(state_hash),
                        static_cast<unsigned long long>(battle_hash),
                        static_cast<unsigned long long>(p0_hash),
                        static_cast<unsigned long long>(p1_hash),
                        has_local ? 1 : 0,
                        mismatch ? 1 : 0,
                        static_cast<unsigned long long>(slot.local_state),
                        static_cast<unsigned long long>(slot.local_battle),
                        static_cast<unsigned long long>(slot.local_p0),
                        static_cast<unsigned long long>(slot.local_p1));
    }
    if (mismatch && !sNetplayLoggedFirstHashMismatch) {
        sNetplayLoggedFirstHashMismatch = true;
        NetplayDebugLog("D first=1 src=remote f=%u ls=%016llx rs=%016llx lb=%016llx rb=%016llx lp0=%016llx rp0=%016llx lp1=%016llx rp1=%016llx\n",
                        frame,
                        static_cast<unsigned long long>(slot.local_state),
                        static_cast<unsigned long long>(state_hash),
                        static_cast<unsigned long long>(slot.local_battle),
                        static_cast<unsigned long long>(battle_hash),
                        static_cast<unsigned long long>(slot.local_p0),
                        static_cast<unsigned long long>(p0_hash),
                        static_cast<unsigned long long>(slot.local_p1),
                        static_cast<unsigned long long>(p1_hash));
    }
}

void PollInputPackets(SocketHandle socket_handle)
{
    for (;;) {
        std::uint8_t packet_buffer[kNetplayMaxPacketBytes]{};
        sockaddr_in from_address{};
#ifdef _WIN32
        int from_length = sizeof(from_address);
#else
        socklen_t from_length = sizeof(from_address);
#endif
        const int received = recvfrom(socket_handle, reinterpret_cast<char*>(packet_buffer), sizeof(packet_buffer), 0,
                                      reinterpret_cast<sockaddr*>(&from_address), &from_length);
        if (received <= 0) {
            break;
        }
        if (received < 8) {
            continue;
        }
        if (received >= static_cast<int>(offsetof(NetplayInputPacket, pad)) &&
            std::memcmp(packet_buffer, "BNI1", 4) == 0) {
            auto* input_packet = reinterpret_cast<NetplayInputPacket*>(packet_buffer);
            if (ntohl(input_packet->magic) != kNetplayMagic) {
                continue;
            }
            const std::uint32_t pad_size = ntohl(input_packet->pad_size);
            if (pad_size > kNetplayMaxPadBytes ||
                received < static_cast<int>(offsetof(NetplayInputPacket, pad) + pad_size)) {
                continue;
            }
            StoreRemoteInput(*input_packet, static_cast<std::size_t>(received));
        } else if (received >= static_cast<int>(sizeof(NetplayHashPacket)) &&
                   std::memcmp(packet_buffer, "BNH1", 4) == 0) {
            auto* hash_packet = reinterpret_cast<NetplayHashPacket*>(packet_buffer);
            if (ntohl(hash_packet->magic) == kNetplayMagic) {
                StoreRemoteHash(*hash_packet);
            }
        }
    }
}

bool BindHostSocket(SocketHandle socket_handle, std::uint32_t port)
{
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_ANY);
    address.sin_port = htons(static_cast<unsigned short>(port));

    if (bind(socket_handle, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0) {
        return true;
    }
    NetplayDebugLog("HB port=%u err=%d\n", port, LastSocketError());
    return false;
}

std::uint32_t MakeStartNonce()
{
    const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto wall = std::chrono::system_clock::now().time_since_epoch().count();
    std::uint32_t nonce = static_cast<std::uint32_t>(now ^ (now >> 32) ^ wall ^ (wall >> 32));
    if (nonce == 0) {
        nonce = kNetplayMagic;
    }
    return nonce;
}

bool ParseJoin(const char* message, std::uint32_t* out_character, std::uint32_t* out_delay)
{
    unsigned int magic = 0;
    unsigned int character = 0;
    unsigned int delay = 0;

    if (std::sscanf(message, "BSNP1 JOIN %x %u %u", &magic, &character, &delay) != 3) {
        return false;
    }
    if (magic != kNetplayMagic) {
        return false;
    }
    *out_character = ClampCharacter(character);
    *out_delay = ClampDelay(delay);
    return true;
}

bool ParseStart(const char* message, NetplayStartInfo* out_start, std::uint32_t* out_start_nonce)
{
    unsigned int magic = 0;
    unsigned int nonce = 0;
    unsigned int p1 = 0;
    unsigned int p2 = 0;
    unsigned int stocks = 0;
    unsigned int delay = 0;

    if (std::sscanf(message, "BSNP1 START %x %x %u %u %u %u", &magic, &nonce, &p1, &p2, &stocks, &delay) != 6) {
        return false;
    }
    if (magic != kNetplayMagic) {
        return false;
    }
    out_start->p1_character = ClampCharacter(p1);
    out_start->p2_character = ClampCharacter(p2);
    out_start->stocks = ClampStocks(stocks);
    out_start->frame_delay = ClampDelay(delay);
    out_start->local_player_index = 1;
    if (out_start_nonce != nullptr) {
        *out_start_nonce = nonce;
    }
    return true;
}

bool ParseAck(const char* message, std::uint32_t expected_nonce)
{
    unsigned int magic = 0;
    unsigned int nonce = 0;
    if (std::sscanf(message, "BSNP1 ACK %x %x", &magic, &nonce) != 2) {
        return false;
    }
    return magic == kNetplayMagic && nonce == expected_nonce;
}

bool ParseGo(const char* message, std::uint32_t expected_nonce, std::uint32_t* out_delay_ms)
{
    unsigned int magic = 0;
    unsigned int nonce = 0;
    unsigned int delay_ms = 0;
    if (std::sscanf(message, "BSNP1 GO %x %x %u", &magic, &nonce, &delay_ms) != 3) {
        return false;
    }
    if (magic != kNetplayMagic || nonce != expected_nonce) {
        return false;
    }
    *out_delay_ms = delay_ms;
    return true;
}

bool ParseCommit(const char* message, std::uint32_t expected_nonce, std::uint32_t* out_delay_ms)
{
    unsigned int magic = 0;
    unsigned int nonce = 0;
    unsigned int delay_ms = 0;
    if (std::sscanf(message, "BSNP1 COMMIT %x %x %u", &magic, &nonce, &delay_ms) != 3) {
        return false;
    }
    if (magic != kNetplayMagic || nonce != expected_nonce) {
        return false;
    }
    *out_delay_ms = delay_ms;
    return true;
}

bool ParseCommitAck(const char* message, std::uint32_t expected_nonce)
{
    unsigned int magic = 0;
    unsigned int nonce = 0;
    if (std::sscanf(message, "BSNP1 COMMITACK %x %x", &magic, &nonce) != 2) {
        return false;
    }
    return magic == kNetplayMagic && nonce == expected_nonce;
}

bool ParseGoAck(const char* message, std::uint32_t expected_nonce)
{
    unsigned int magic = 0;
    unsigned int nonce = 0;
    if (std::sscanf(message, "BSNP1 GOACK %x %x", &magic, &nonce) != 2) {
        return false;
    }
    return magic == kNetplayMagic && nonce == expected_nonce;
}

bool ParsePing(const char* message, std::uint32_t* out_nonce)
{
    unsigned int magic = 0;
    unsigned int nonce = 0;
    if (std::sscanf(message, "BSNP1 PING %x %u", &magic, &nonce) != 2) {
        return false;
    }
    if (magic != kNetplayMagic) {
        return false;
    }
    *out_nonce = nonce;
    return true;
}

bool ParsePong(const char* message, std::uint32_t expected_nonce)
{
    unsigned int magic = 0;
    unsigned int nonce = 0;
    if (std::sscanf(message, "BSNP1 PONG %x %u", &magic, &nonce) != 2) {
        return false;
    }
    return magic == kNetplayMagic && nonce == expected_nonce;
}

bool MeasureHostPing(SocketHandle socket_handle, const sockaddr_in& host_address, std::uint32_t* out_ping_ms)
{
    const std::uint32_t nonce = static_cast<std::uint32_t>(
        std::chrono::steady_clock::now().time_since_epoch().count() & 0xffffffffu);
    char ping_message[96]{};
    std::snprintf(ping_message, sizeof(ping_message), "BSNP1 PING %08x %u", kNetplayMagic, nonce);

    for (int attempt = 0; attempt < 5 && !sNetplayStop.load(); attempt++) {
        const auto start_time = std::chrono::steady_clock::now();
        const int sent = sendto(socket_handle,
                                ping_message,
                                static_cast<int>(std::strlen(ping_message)),
                                0,
                                reinterpret_cast<const sockaddr*>(&host_address),
                                sizeof(host_address));
        NetplayDebugLog("PS a=%d n=%d err=%d\n", attempt, sent, sent <= 0 ? LastSocketError() : 0);
        if (sent <= 0) {
            continue;
        }

        for (int wait_index = 0; wait_index < 1000 && !sNetplayStop.load(); wait_index++) {
            char buffer[256]{};
            sockaddr_in from_address{};
#ifdef _WIN32
            int from_length = sizeof(from_address);
#else
            socklen_t from_length = sizeof(from_address);
#endif
            const int received = recvfrom(socket_handle,
                                          buffer,
                                          sizeof(buffer) - 1,
                                          0,
                                          reinterpret_cast<sockaddr*>(&from_address),
                                          &from_length);
            if (received <= 0) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                continue;
            }
            buffer[received] = '\0';
            if (!ParsePong(buffer, nonce)) {
                NetplayDebugLog("PR bad n=%d msg=%.24s\n", received, buffer);
                continue;
            }
            const auto end_time = std::chrono::steady_clock::now();
            *out_ping_ms = static_cast<std::uint32_t>(
                std::chrono::duration_cast<std::chrono::milliseconds>(end_time - start_time).count());
            NetplayDebugLog("PO ms=%u a=%d\n", *out_ping_ms, attempt);
            return true;
        }
    }
    NetplayDebugLog("PO fail\n");
    return false;
}

void HostThread(std::uint32_t character,
                std::uint32_t stocks,
                std::uint32_t port,
                std::uint32_t frame_delay,
                bool use_traversal)
{
    if (!InitSockets()) {
        SetStatus("Host failed: socket init failed");
        return;
    }

    SocketHandle socket_handle = MakeUdpSocket();
    if (socket_handle == kInvalidSocket) {
        SetStatus("Host failed: socket create failed");
        ShutdownSockets();
        return;
    }

    if (!BindHostSocket(socket_handle, port)) {
        SetStatus("Host failed: port unavailable");
        CloseSocket(socket_handle);
        ShutdownSockets();
        return;
    }

    SetBoundPort(port);
    TraversalHostState traversal{};
    traversal.enabled = use_traversal;
    if (use_traversal) {
        if (!ResolveIPv4(kTraversalHost, kTraversalPort, &traversal.server_address)) {
            SetStatus("Traversal failed: server lookup");
            CloseSocket(socket_handle);
            ShutdownSockets();
            return;
        }
        SetStatus("Claiming connect code");
        NetplayDebugLog("TL host=%s port=%u\n", kTraversalHost, kTraversalPort);
    } else {
        SetStatus("Waiting for connection");
    }
    NetplayDebugLog("HL port=%u\n", port);
    port_log("SSB64 netplay: hosting on UDP port %u\n", port);

    auto next_claim_time = std::chrono::steady_clock::now();
    auto next_open_time = std::chrono::steady_clock::now();
    int claim_attempts = 0;

    while (!sNetplayStop.load()) {
        const auto now = std::chrono::steady_clock::now();
        if (traversal.enabled) {
            if (traversal.token.empty()) {
                if (now >= next_claim_time) {
                    SendTraversalPacket(socket_handle, traversal.server_address, std::string(kTraversalProtocol) + "|CLAIM|AUTO");
                    claim_attempts++;
                    NetplayDebugLog("TQ claim=%d\n", claim_attempts);
                    next_claim_time = now + std::chrono::seconds(2);
                }
            } else if (!traversal.has_session) {
                if (now >= next_open_time) {
                    SendTraversalPacket(socket_handle,
                                        traversal.server_address,
                                        std::string(kTraversalProtocol) + "|HOSTOPEN|" + traversal.token);
                    NetplayDebugLog("TQ open\n");
                    next_open_time = now + std::chrono::seconds(2);
                }
            } else if (now >= traversal.next_keepalive) {
                SendTraversalPacket(socket_handle,
                                    traversal.server_address,
                                    std::string(kTraversalProtocol) + "|HOSTKEEP|" + traversal.token);
                traversal.next_keepalive = now + std::chrono::seconds(10);
            }
            if (traversal.has_peer &&
                traversal.peer_deadline.time_since_epoch().count() != 0 &&
                now < traversal.peer_deadline &&
                (traversal.next_punch.time_since_epoch().count() == 0 || now >= traversal.next_punch)) {
                SendTraversalPunch(socket_handle, traversal.peer_address, traversal.live_token);
                traversal.next_punch = now + std::chrono::milliseconds(100);
            }
        }

        char buffer[256]{};
        sockaddr_in peer_address{};
#ifdef _WIN32
        int peer_length = sizeof(peer_address);
#else
        socklen_t peer_length = sizeof(peer_address);
#endif
        const int received = recvfrom(socket_handle, buffer, sizeof(buffer) - 1, 0,
                                      reinterpret_cast<sockaddr*>(&peer_address), &peer_length);
        if (received <= 0) {
            continue;
        }
        buffer[received] = '\0';
        if (HandleTraversalPacket(buffer, received, traversal.enabled ? &traversal : nullptr, nullptr, socket_handle)) {
            continue;
        }
        char peer_ip[64]{};
        inet_ntop(AF_INET, &peer_address.sin_addr, peer_ip, sizeof(peer_ip));
        NetplayDebugLog("HJ from=%s:%u n=%d msg=%.24s\n",
                        peer_ip,
                        ntohs(peer_address.sin_port),
                        received,
                        buffer);
        if (traversal.enabled && ntohs(peer_address.sin_port) == kTraversalPort) {
            LogPacketHex("TX unknown", reinterpret_cast<const std::uint8_t*>(buffer), received);
        }

        std::uint32_t ping_nonce = 0;
        if (ParsePing(buffer, &ping_nonce)) {
            char pong_message[96]{};
            std::snprintf(pong_message, sizeof(pong_message), "BSNP1 PONG %08x %u", kNetplayMagic, ping_nonce);
            sendto(socket_handle,
                   pong_message,
                   static_cast<int>(std::strlen(pong_message)),
                   0,
                   reinterpret_cast<sockaddr*>(&peer_address),
                   peer_length);
            NetplayDebugLog("HP nonce=%u\n", ping_nonce);
            continue;
        }

        std::uint32_t remote_character = 0;
        std::uint32_t remote_delay = 0;
        if (!ParseJoin(buffer, &remote_character, &remote_delay)) {
            NetplayDebugLog("HJ bad\n");
            continue;
        }

        NetplayStartInfo start{};
        start.p1_character = ClampCharacter(character);
        start.p2_character = remote_character;
        start.stocks = ClampStocks(stocks);
        start.frame_delay = ClampDelay(std::max(frame_delay, remote_delay));
        start.local_player_index = 0;
        const std::uint32_t start_nonce = MakeStartNonce();

        char reply[128]{};
        std::snprintf(reply, sizeof(reply), "BSNP1 START %08x %08x %u %u %u %u",
                      kNetplayMagic,
                      start_nonce,
                      start.p1_character,
                      start.p2_character,
                      start.stocks,
                      start.frame_delay);
        PublishSocket(socket_handle, peer_address);
        SetStatus("Syncing match");

        bool got_ack = false;
        for (int attempt = 0; attempt < 240 && !sNetplayStop.load(); attempt++) {
            sendto(socket_handle, reply, static_cast<int>(std::strlen(reply)), 0,
                   reinterpret_cast<sockaddr*>(&peer_address), peer_length);

            for (int drain_count = 0; drain_count < 64 && !sNetplayStop.load(); drain_count++) {
                char ack_buffer[256]{};
                sockaddr_in ack_address{};
#ifdef _WIN32
                int ack_length = sizeof(ack_address);
#else
                socklen_t ack_length = sizeof(ack_address);
#endif
                const int ack_received = recvfrom(socket_handle, ack_buffer, sizeof(ack_buffer) - 1, 0,
                                                  reinterpret_cast<sockaddr*>(&ack_address), &ack_length);
                if (ack_received <= 0) {
                    break;
                }
                ack_buffer[ack_received] = '\0';
                if (ParseAck(ack_buffer, start_nonce)) {
                    NetplayDebugLog("HA ok attempt=%d drain=%d\n", attempt, drain_count);
                    got_ack = true;
                    break;
                }
                std::uint32_t duplicate_character = 0;
                std::uint32_t duplicate_delay = 0;
                if (ParseJoin(ack_buffer, &duplicate_character, &duplicate_delay)) {
                    continue;
                }
                if (ack_received >= static_cast<int>(offsetof(NetplayInputPacket, pad))) {
                    auto* input_packet = reinterpret_cast<NetplayInputPacket*>(ack_buffer);
                    if (std::memcmp(input_packet->tag, "BNI1", 4) == 0) {
                        StoreRemoteInput(*input_packet, static_cast<std::size_t>(ack_received));
                    }
                }
            }
            if (got_ack) {
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(30));
        }

        if (!got_ack) {
            NetplayDebugLog("HA timeout\n");
            SetStatus("Waiting for connection");
            continue;
        }

        char go_message[128]{};
        std::snprintf(go_message, sizeof(go_message), "BSNP1 GO %08x %08x %u",
                      kNetplayMagic,
                      start_nonce,
                      kNetplayStartDelayMs);
        bool got_go_ack = false;
        auto first_go_send_time = std::chrono::steady_clock::time_point{};
        auto go_ack_time = std::chrono::steady_clock::time_point{};
        for (int attempt = 0; attempt < 120 && !sNetplayStop.load(); attempt++) {
            const auto send_time = std::chrono::steady_clock::now();
            if (attempt == 0) {
                first_go_send_time = send_time;
            }
            if (traversal.enabled && traversal.has_peer) {
                SendTraversalPunch(socket_handle, peer_address, traversal.live_token);
            }
            sendto(socket_handle, go_message, static_cast<int>(std::strlen(go_message)), 0,
                   reinterpret_cast<sockaddr*>(&peer_address), peer_length);
            if (attempt < 5 || (attempt % 30) == 0) {
                NetplayDebugLog("HS go attempt=%d\n", attempt);
            }

            for (int drain_count = 0; drain_count < 64 && !sNetplayStop.load(); drain_count++) {
                char go_ack_buffer[256]{};
                sockaddr_in go_ack_address{};
#ifdef _WIN32
                int go_ack_length = sizeof(go_ack_address);
#else
                socklen_t go_ack_length = sizeof(go_ack_address);
#endif
                const int go_ack_received = recvfrom(socket_handle, go_ack_buffer, sizeof(go_ack_buffer) - 1, 0,
                                                     reinterpret_cast<sockaddr*>(&go_ack_address), &go_ack_length);
                if (go_ack_received <= 0) {
                    break;
                }
                go_ack_buffer[go_ack_received] = '\0';
                if (ParseGoAck(go_ack_buffer, start_nonce)) {
                    go_ack_time = std::chrono::steady_clock::now();
                    NetplayDebugLog("HG ok attempt=%d drain=%d\n", attempt, drain_count);
                    got_go_ack = true;
                    break;
                }
                if (ParseAck(go_ack_buffer, start_nonce)) {
                    continue;
                }
                if (go_ack_received >= static_cast<int>(offsetof(NetplayInputPacket, pad))) {
                    auto* input_packet = reinterpret_cast<NetplayInputPacket*>(go_ack_buffer);
                    if (std::memcmp(input_packet->tag, "BNI1", 4) == 0) {
                        StoreRemoteInput(*input_packet, static_cast<std::size_t>(go_ack_received));
                    }
                }
            }
            if (got_go_ack) {
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(15));
        }

        if (!got_go_ack) {
            NetplayDebugLog("HG timeout\n");
            SetStatus("Waiting for connection");
            continue;
        }

        SetStatus("Match synced; starting");
        std::uint32_t rtt_ms = 0;
        if (first_go_send_time.time_since_epoch().count() != 0 &&
            go_ack_time.time_since_epoch().count() != 0 &&
            go_ack_time >= first_go_send_time) {
            rtt_ms = static_cast<std::uint32_t>(
                std::chrono::duration_cast<std::chrono::milliseconds>(go_ack_time - first_go_send_time).count());
        }
        SetLastPing(rtt_ms, rtt_ms != 0);
        const std::uint32_t commit_delay_ms = traversal.enabled ? kTraversalStartDelayMs : kNetplayStartDelayMs;
        const std::uint32_t host_wait_ms = commit_delay_ms;
        char commit_message[128]{};
        std::snprintf(commit_message, sizeof(commit_message), "BSNP1 COMMIT %08x %08x %u",
                      kNetplayMagic,
                      start_nonce,
                      commit_delay_ms);
        port_log("SSB64 netplay: host synced p1=%u p2=%u stocks=%u local_delay=%u remote_delay=%u countdown_ms=%u go_ack=1\n",
                 start.p1_character,
                 start.p2_character,
                 start.stocks,
                 start.frame_delay,
                 remote_delay,
                 host_wait_ms);
        NetplayDebugLog("GO rtt=%u commit=%u wait=%u\n", rtt_ms, commit_delay_ms, host_wait_ms);
        const auto start_deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(host_wait_ms);
        std::uint32_t commit_count = 0;
        std::uint32_t commit_rx_log_count = 0;
        bool got_commit_ack = false;
        while (!sNetplayStop.load() && std::chrono::steady_clock::now() < start_deadline) {
            if (traversal.enabled && traversal.has_peer) {
                SendTraversalPunch(socket_handle, peer_address, traversal.live_token);
            }
            sendto(socket_handle, commit_message, static_cast<int>(std::strlen(commit_message)), 0,
                   reinterpret_cast<sockaddr*>(&peer_address), peer_length);
            commit_count++;
            if (commit_count <= 5 || (commit_count % 60) == 0) {
                NetplayDebugLog("HS commit n=%u ack=%u\n", commit_count, got_commit_ack ? 1 : 0);
            }

            for (int drain_count = 0; drain_count < 64 && !sNetplayStop.load(); drain_count++) {
                char commit_ack_buffer[256]{};
                sockaddr_in commit_ack_address{};
#ifdef _WIN32
                int commit_ack_length = sizeof(commit_ack_address);
#else
                socklen_t commit_ack_length = sizeof(commit_ack_address);
#endif
                const int commit_ack_received = recvfrom(socket_handle,
                                                         commit_ack_buffer,
                                                         sizeof(commit_ack_buffer) - 1,
                                                         0,
                                                         reinterpret_cast<sockaddr*>(&commit_ack_address),
                                                         &commit_ack_length);
                if (commit_ack_received <= 0) {
                    break;
                }
                commit_ack_buffer[commit_ack_received] = '\0';
                if (ParseCommitAck(commit_ack_buffer, start_nonce)) {
                    NetplayDebugLog("GC commitack n=%u drain=%d\n", commit_count, drain_count);
                    got_commit_ack = true;
                    continue;
                }
                if (ParseGoAck(commit_ack_buffer, start_nonce)) {
                    if (commit_rx_log_count < 10 || (commit_rx_log_count % 60) == 0) {
                        NetplayDebugLog("GC goack n=%u drain=%d\n", commit_count, drain_count);
                    }
                    commit_rx_log_count++;
                    continue;
                }
                if (commit_ack_received >= static_cast<int>(offsetof(NetplayInputPacket, pad))) {
                    auto* input_packet = reinterpret_cast<NetplayInputPacket*>(commit_ack_buffer);
                    if (std::memcmp(input_packet->tag, "BNI1", 4) == 0) {
                        StoreRemoteInput(*input_packet, static_cast<std::size_t>(commit_ack_received));
                    } else if (commit_rx_log_count < 10 || (commit_rx_log_count % 60) == 0) {
                        NetplayDebugLog("GC bad n=%u drain=%d bytes=%d msg=%.48s\n",
                                        commit_count,
                                        drain_count,
                                        commit_ack_received,
                                        commit_ack_buffer);
                        commit_rx_log_count++;
                    }
                } else if (commit_rx_log_count < 10 || (commit_rx_log_count % 60) == 0) {
                    NetplayDebugLog("GC bad n=%u drain=%d bytes=%d msg=%.48s\n",
                                    commit_count,
                                    drain_count,
                                    commit_ack_received,
                                    commit_ack_buffer);
                    commit_rx_log_count++;
                }
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(15));
        }
        NetplayDebugLog("GC n=%u ack=%d\n", commit_count, got_commit_ack ? 1 : 0);
        if (!got_commit_ack) {
            NetplayDebugLog("GC timeout n=%u\n", commit_count);
            SetStatus("Waiting for connection");
            continue;
        }
        SetPendingStart(start);
        NetplayDebugLog("GS pending_start\n");
        if (traversal.enabled && !traversal.live_token.empty()) {
            SendTraversalPacket(socket_handle,
                                traversal.server_address,
                                std::string(kTraversalProtocol) + "|HOSTCLOSE|" + traversal.token);
            traversal.has_session = false;
            traversal.live_token.clear();
        }

        while (!sNetplayStop.load()) {
            PollInputPackets(socket_handle);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        break;
    }

    ClearPublishedSocket(socket_handle);
    CloseSocket(socket_handle);
    ShutdownSockets();
}

void JoinThread(std::string ip,
                std::uint32_t port,
                std::uint32_t character,
                std::uint32_t frame_delay,
                bool use_traversal)
{
    if (!InitSockets()) {
        SetStatus("Join failed: socket init failed");
        return;
    }

    SocketHandle socket_handle = MakeUdpSocket();
    if (socket_handle == kInvalidSocket) {
        SetStatus("Join failed: socket create failed");
        ShutdownSockets();
        return;
    }

    sockaddr_in host_address{};
    TraversalJoinState traversal{};
    traversal.enabled = use_traversal;
    traversal.code = NormalizeTraversalCode(ip);
    sockaddr_in traversal_server{};
    if (use_traversal) {
        if (traversal.code.empty()) {
            SetStatus("Join failed: missing code");
            CloseSocket(socket_handle);
            ShutdownSockets();
            return;
        }
        if (!ResolveIPv4(kTraversalHost, kTraversalPort, &traversal_server)) {
            SetStatus("Traversal failed: server lookup");
            CloseSocket(socket_handle);
            ShutdownSockets();
            return;
        }
        traversal.next_join = std::chrono::steady_clock::now();
        traversal.deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
        SetStatus("Resolving connect code");
        NetplayDebugLog("TJ code=%s host=%s port=%u\n", traversal.code.c_str(), kTraversalHost, kTraversalPort);
    } else {
        if (!ResolveIPv4(ip.c_str(), port, &host_address)) {
            NetplayDebugLog("JI bad_ip=%s\n", ip.c_str());
            SetStatus("Join failed: invalid IP");
            CloseSocket(socket_handle);
            ShutdownSockets();
            return;
        }
    }

    SetBoundPort(port);
    SetStatus("Waiting for connection");
    port_log("SSB64 netplay: joining %s:%u traversal=%d\n", ip.c_str(), port, use_traversal ? 1 : 0);
    NetplayDebugLog("JL ip=%s port=%u\n", ip.c_str(), port);

    if (use_traversal) {
        while (!sNetplayStop.load() && !traversal.has_host) {
            const auto now = std::chrono::steady_clock::now();
            if (traversal.deadline.time_since_epoch().count() != 0 && now >= traversal.deadline) {
                SetStatus("Traversal failed: timeout");
                NetplayDebugLog("TT join_timeout\n");
                CloseSocket(socket_handle);
                ShutdownSockets();
                return;
            }
            if (traversal.next_join.time_since_epoch().count() == 0 || now >= traversal.next_join) {
                const std::uint32_t nonce = static_cast<std::uint32_t>(
                    now.time_since_epoch().count() & 0xffffffffu);
                const std::string message = std::string(kTraversalProtocol) + "|JOIN|" + traversal.code + "|" + std::to_string(nonce);
                SendTraversalPacket(socket_handle, traversal_server, message);
                traversal.next_join = now + std::chrono::seconds(3);
                NetplayDebugLog("TQ join\n");
            }

            char buffer[256]{};
            sockaddr_in from_address{};
#ifdef _WIN32
            int from_length = sizeof(from_address);
#else
            socklen_t from_length = sizeof(from_address);
#endif
            const int received = recvfrom(socket_handle, buffer, sizeof(buffer) - 1, 0,
                                          reinterpret_cast<sockaddr*>(&from_address), &from_length);
            if (received > 0) {
                buffer[received] = '\0';
                if (!HandleTraversalPacket(buffer, received, nullptr, &traversal, socket_handle)) {
                    LogPacketHex("TX unknown", reinterpret_cast<const std::uint8_t*>(buffer), received);
                }
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        host_address = traversal.host_address;
        port = ntohs(host_address.sin_port);
        SetStatus("Punching host");
    }

    if (use_traversal) {
        SetLastPing(0, false);
        SetStatus("Connecting via traversal");
    } else {
        SetStatus("Pinging host");
        std::uint32_t measured_ping_ms = 0;
        if (MeasureHostPing(socket_handle, host_address, &measured_ping_ms)) {
            SetLastPing(measured_ping_ms, true);
            SetStatus("Waiting for connection");
        } else {
            SetLastPing(0, false);
            SetStatus("Ping failed; connecting");
        }
    }

    char join_message[128]{};
    std::snprintf(join_message, sizeof(join_message), "BSNP1 JOIN %08x %u %u",
                  kNetplayMagic,
                  ClampCharacter(character),
                  ClampDelay(frame_delay));
    char ack_message[64]{};
    char go_ack_message[64]{};
    char commit_ack_message[64]{};
    while (!sNetplayStop.load()) {
        const auto join_loop_now = std::chrono::steady_clock::now();
        if (use_traversal && traversal.has_host &&
            (traversal.next_punch.time_since_epoch().count() == 0 || join_loop_now >= traversal.next_punch)) {
            SendTraversalPunch(socket_handle, host_address, traversal.token);
            traversal.next_punch = join_loop_now + std::chrono::milliseconds(100);
        }
        const int join_sent = sendto(socket_handle, join_message, static_cast<int>(std::strlen(join_message)), 0,
                                     reinterpret_cast<sockaddr*>(&host_address), sizeof(host_address));
        static int join_log_count = 0;
        if (join_sent <= 0 || join_log_count < 20 || (join_log_count % 60) == 0) {
            NetplayDebugLog("JS n=%d err=%d\n", join_sent, join_sent <= 0 ? LastSocketError() : 0);
            join_log_count++;
        }

        char buffer[256]{};
        sockaddr_in from_address{};
#ifdef _WIN32
        int from_length = sizeof(from_address);
#else
        socklen_t from_length = sizeof(from_address);
#endif
        const int received = recvfrom(socket_handle, buffer, sizeof(buffer) - 1, 0,
                                      reinterpret_cast<sockaddr*>(&from_address), &from_length);
        if (received <= 0) {
            std::this_thread::sleep_for(std::chrono::milliseconds(15));
            continue;
        }
        buffer[received] = '\0';
        if (HandleTraversalPacket(buffer, received, nullptr, use_traversal ? &traversal : nullptr, socket_handle)) {
            continue;
        }
        char from_ip[64]{};
        inet_ntop(AF_INET, &from_address.sin_addr, from_ip, sizeof(from_ip));
        NetplayDebugLog("JR from=%s:%u n=%d msg=%.24s\n",
                        from_ip,
                        ntohs(from_address.sin_port),
                        received,
                        buffer);

        NetplayStartInfo start{};
        std::uint32_t start_nonce = 0;
        if (received >= static_cast<int>(offsetof(NetplayInputPacket, pad)) &&
                   std::memcmp(buffer, "BNI1", 4) == 0) {
            auto* input_packet = reinterpret_cast<NetplayInputPacket*>(buffer);
            if (ntohl(input_packet->magic) == kNetplayMagic) {
                StoreRemoteInput(*input_packet, static_cast<std::size_t>(received));
            }
            continue;
        } else if (received >= static_cast<int>(sizeof(NetplayHashPacket)) &&
                   std::memcmp(buffer, "BNH1", 4) == 0) {
            auto* hash_packet = reinterpret_cast<NetplayHashPacket*>(buffer);
            if (ntohl(hash_packet->magic) == kNetplayMagic) {
                StoreRemoteHash(*hash_packet);
            }
            continue;
        } else if (!ParseStart(buffer, &start, &start_nonce)) {
            NetplayDebugLog("JR bad\n");
            continue;
        }
        std::snprintf(ack_message, sizeof(ack_message), "BSNP1 ACK %08x %08x", kNetplayMagic, start_nonce);
        std::snprintf(go_ack_message, sizeof(go_ack_message), "BSNP1 GOACK %08x %08x", kNetplayMagic, start_nonce);
        std::snprintf(commit_ack_message, sizeof(commit_ack_message), "BSNP1 COMMITACK %08x %08x", kNetplayMagic, start_nonce);

        PublishSocket(socket_handle, host_address);
        SetStatus("Syncing match");
        std::uint32_t start_delay_ms = kNetplayStartDelayMs;
        bool got_go = false;
        for (int ack_attempt = 0; ack_attempt < 8; ack_attempt++) {
            sendto(socket_handle, ack_message, static_cast<int>(std::strlen(ack_message)), 0,
                   reinterpret_cast<sockaddr*>(&host_address), sizeof(host_address));
        }
        for (int attempt = 0; !got_go && attempt < 120 && !sNetplayStop.load(); attempt++) {
            sendto(socket_handle, ack_message, static_cast<int>(std::strlen(ack_message)), 0,
                   reinterpret_cast<sockaddr*>(&host_address), sizeof(host_address));
            if (attempt < 5 || (attempt % 30) == 0) {
                NetplayDebugLog("CS ack attempt=%d\n", attempt);
            }

            char go_buffer[256]{};
            sockaddr_in go_address{};
#ifdef _WIN32
            int go_length = sizeof(go_address);
#else
            socklen_t go_length = sizeof(go_address);
#endif
            const int go_received = recvfrom(socket_handle, go_buffer, sizeof(go_buffer) - 1, 0,
                                             reinterpret_cast<sockaddr*>(&go_address), &go_length);
            if (go_received > 0) {
                go_buffer[go_received] = '\0';
                if (ParseGo(go_buffer, start_nonce, &start_delay_ms)) {
                    NetplayDebugLog("JG ok attempt=%d\n", attempt);
                    for (int ack_attempt = 0; ack_attempt < 8; ack_attempt++) {
                        sendto(socket_handle, go_ack_message, static_cast<int>(std::strlen(go_ack_message)), 0,
                               reinterpret_cast<sockaddr*>(&host_address), sizeof(host_address));
                    }
                    got_go = true;
                    break;
                }
                NetplayStartInfo duplicate_start{};
                std::uint32_t duplicate_start_nonce = 0;
                if (ParseStart(go_buffer, &duplicate_start, &duplicate_start_nonce)) {
                    continue;
                }
                if (go_received >= static_cast<int>(offsetof(NetplayInputPacket, pad))) {
                    auto* input_packet = reinterpret_cast<NetplayInputPacket*>(go_buffer);
                    if (std::memcmp(input_packet->tag, "BNI1", 4) == 0) {
                        StoreRemoteInput(*input_packet, static_cast<std::size_t>(go_received));
                    }
                }
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(30));
        }

        if (!got_go) {
            NetplayDebugLog("JG timeout\n");
            SetStatus("Waiting for connection");
            continue;
        }

        SetStatus("Waiting for host commit");
        bool got_commit = false;
        std::uint32_t commit_rx_log_count = 0;
        for (int attempt = 0; attempt < 240 && !sNetplayStop.load(); attempt++) {
            if (use_traversal && traversal.has_host) {
                SendTraversalPunch(socket_handle, host_address, traversal.token);
            }
            sendto(socket_handle, go_ack_message, static_cast<int>(std::strlen(go_ack_message)), 0,
                   reinterpret_cast<sockaddr*>(&host_address), sizeof(host_address));
            if (attempt < 5 || (attempt % 60) == 0) {
                NetplayDebugLog("CS goack attempt=%d\n", attempt);
            }

            char commit_buffer[256]{};
            sockaddr_in commit_address{};
#ifdef _WIN32
            int commit_length = sizeof(commit_address);
#else
            socklen_t commit_length = sizeof(commit_address);
#endif
            const int commit_received = recvfrom(socket_handle,
                                                 commit_buffer,
                                                 sizeof(commit_buffer) - 1,
                                                 0,
                                                 reinterpret_cast<sockaddr*>(&commit_address),
                                                 &commit_length);
            if (commit_received > 0) {
                commit_buffer[commit_received] = '\0';
                if (ParseCommit(commit_buffer, start_nonce, &start_delay_ms)) {
                    NetplayDebugLog("JC ok attempt=%d wait=%u\n", attempt, start_delay_ms);
                    for (int ack_attempt = 0; ack_attempt < 8; ack_attempt++) {
                        sendto(socket_handle, commit_ack_message, static_cast<int>(std::strlen(commit_ack_message)), 0,
                               reinterpret_cast<sockaddr*>(&host_address), sizeof(host_address));
                    }
                    got_commit = true;
                    break;
                }
                std::uint32_t duplicate_go_delay_ms = 0;
                if (ParseGo(commit_buffer, start_nonce, &duplicate_go_delay_ms)) {
                    if (commit_rx_log_count < 10 || (commit_rx_log_count % 60) == 0) {
                        NetplayDebugLog("JC go attempt=%d wait=%u\n", attempt, duplicate_go_delay_ms);
                    }
                    commit_rx_log_count++;
                    continue;
                }
                if (commit_received >= static_cast<int>(offsetof(NetplayInputPacket, pad))) {
                    auto* input_packet = reinterpret_cast<NetplayInputPacket*>(commit_buffer);
                    if (std::memcmp(input_packet->tag, "BNI1", 4) == 0) {
                        StoreRemoteInput(*input_packet, static_cast<std::size_t>(commit_received));
                    } else if (commit_rx_log_count < 10 || (commit_rx_log_count % 60) == 0) {
                        NetplayDebugLog("JC bad attempt=%d bytes=%d msg=%.48s\n",
                                        attempt,
                                        commit_received,
                                        commit_buffer);
                        commit_rx_log_count++;
                    }
                } else if (commit_rx_log_count < 10 || (commit_rx_log_count % 60) == 0) {
                    NetplayDebugLog("JC bad attempt=%d bytes=%d msg=%.48s\n",
                                    attempt,
                                    commit_received,
                                    commit_buffer);
                    commit_rx_log_count++;
                }
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(15));
        }

        if (!got_commit) {
            NetplayDebugLog("JC timeout\n");
            SetStatus("Waiting for connection");
            continue;
        }

        port_log("SSB64 netplay: join synced p1=%u p2=%u stocks=%u local_delay=%u countdown_ms=%u go_ack=1\n",
                 start.p1_character,
                 start.p2_character,
                 start.stocks,
                 start.frame_delay,
                 start_delay_ms);
        NetplayDebugLog("GO rtt=0 wait=%u\n", start_delay_ms);
        const auto start_deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(start_delay_ms);
        std::uint32_t go_ack_count = 0;
        while (!sNetplayStop.load() && std::chrono::steady_clock::now() < start_deadline) {
            if (use_traversal && traversal.has_host) {
                SendTraversalPunch(socket_handle, host_address, traversal.token);
            }
            sendto(socket_handle, commit_ack_message, static_cast<int>(std::strlen(commit_ack_message)), 0,
                   reinterpret_cast<sockaddr*>(&host_address), sizeof(host_address));
            go_ack_count++;
            if (go_ack_count <= 5 || (go_ack_count % 60) == 0) {
                NetplayDebugLog("CS commitack n=%u\n", go_ack_count);
            }

            char countdown_buffer[256]{};
            sockaddr_in countdown_address{};
#ifdef _WIN32
            int countdown_length = sizeof(countdown_address);
#else
            socklen_t countdown_length = sizeof(countdown_address);
#endif
            const int countdown_received = recvfrom(socket_handle,
                                                    countdown_buffer,
                                                    sizeof(countdown_buffer) - 1,
                                                    0,
                                                    reinterpret_cast<sockaddr*>(&countdown_address),
                                                    &countdown_length);
            if (countdown_received > 0) {
                countdown_buffer[countdown_received] = '\0';
                std::uint32_t duplicate_go_delay_ms = 0;
                if (ParseGo(countdown_buffer, start_nonce, &duplicate_go_delay_ms)) {
                    sendto(socket_handle, go_ack_message, static_cast<int>(std::strlen(go_ack_message)), 0,
                           reinterpret_cast<sockaddr*>(&host_address), sizeof(host_address));
                    continue;
                }
                std::uint32_t duplicate_commit_delay_ms = 0;
                if (ParseCommit(countdown_buffer, start_nonce, &duplicate_commit_delay_ms)) {
                    sendto(socket_handle, commit_ack_message, static_cast<int>(std::strlen(commit_ack_message)), 0,
                           reinterpret_cast<sockaddr*>(&host_address), sizeof(host_address));
                    continue;
                }
                if (countdown_received >= static_cast<int>(offsetof(NetplayInputPacket, pad))) {
                    auto* input_packet = reinterpret_cast<NetplayInputPacket*>(countdown_buffer);
                    if (std::memcmp(input_packet->tag, "BNI1", 4) == 0) {
                        StoreRemoteInput(*input_packet, static_cast<std::size_t>(countdown_received));
                    }
                }
            }

            std::this_thread::sleep_for(std::chrono::milliseconds(15));
        }
        NetplayDebugLog("JA n=%u\n", go_ack_count);
        SetPendingStart(start);
        NetplayDebugLog("JS pending_start\n");

        while (!sNetplayStop.load()) {
            PollInputPackets(socket_handle);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        break;
    }

    ClearPublishedSocket(socket_handle);
    CloseSocket(socket_handle);
    ShutdownSockets();
}

void StopThread()
{
    sNetplayStop.store(true);
    if (sNetplayThread.joinable()) {
        sNetplayThread.join();
    }
    sNetplayStop.store(false);
}

} // namespace

bool NetplayStartHost(std::uint32_t character,
                      std::uint32_t stocks,
                      std::uint32_t port,
                      std::uint32_t frame_delay)
{
    StopThread();
    ResetNetplayDebugLog("host");
    {
        std::lock_guard<std::mutex> lock(sNetplayMutex);
        sNetplayPendingStart = false;
        sNetplayMatchActive = false;
        sNetplayStatus = "Starting host";
        sNetplayBoundPort = port;
        sNetplayLastPingValid = false;
        sNetplayLastPingMs = 0;
        sNetplayTraversalCode.clear();
    }
    ClearInputHistory();
    sNetplayThread = std::thread(HostThread, character, stocks, port, frame_delay, false);
    return true;
}

bool NetplayStartHostTraversal(std::uint32_t character,
                               std::uint32_t stocks,
                               std::uint32_t port,
                               std::uint32_t frame_delay)
{
    StopThread();
    ResetNetplayDebugLog("host");
    {
        std::lock_guard<std::mutex> lock(sNetplayMutex);
        sNetplayPendingStart = false;
        sNetplayMatchActive = false;
        sNetplayStatus = "Starting traversal host";
        sNetplayBoundPort = port;
        sNetplayLastPingValid = false;
        sNetplayLastPingMs = 0;
        sNetplayTraversalCode.clear();
        sNetplayTraversalCode.clear();
    }
    ClearInputHistory();
    sNetplayThread = std::thread(HostThread, character, stocks, port, frame_delay, true);
    return true;
}

bool NetplayStartJoin(const char* ip,
                      std::uint32_t port,
                      std::uint32_t character,
                      std::uint32_t frame_delay)
{
    if (ip == nullptr || ip[0] == '\0') {
        SetStatus("Join failed: missing IP");
        return false;
    }
    StopThread();
    ResetNetplayDebugLog("client");
    {
        std::lock_guard<std::mutex> lock(sNetplayMutex);
        sNetplayPendingStart = false;
        sNetplayMatchActive = false;
        sNetplayStatus = "Starting join";
        sNetplayBoundPort = port;
        sNetplayLastPingValid = false;
        sNetplayLastPingMs = 0;
    }
    ClearInputHistory();
    sNetplayThread = std::thread(JoinThread, std::string(ip), port, character, frame_delay, false);
    return true;
}

bool NetplayStartJoinTraversal(const char* code,
                               std::uint32_t port,
                               std::uint32_t character,
                               std::uint32_t frame_delay)
{
    if (code == nullptr || code[0] == '\0') {
        SetStatus("Join failed: missing code");
        return false;
    }
    StopThread();
    ResetNetplayDebugLog("client");
    {
        std::lock_guard<std::mutex> lock(sNetplayMutex);
        sNetplayPendingStart = false;
        sNetplayMatchActive = false;
        sNetplayStatus = "Starting traversal join";
        sNetplayBoundPort = port;
        sNetplayLastPingValid = false;
        sNetplayLastPingMs = 0;
        sNetplayTraversalCode.clear();
    }
    ClearInputHistory();
    sNetplayThread = std::thread(JoinThread, std::string(code), port, character, frame_delay, true);
    return true;
}

void NetplayStopSession()
{
    StopThread();
    {
        std::lock_guard<std::mutex> lock(sNetplayMutex);
        sNetplayMatchActive = false;
        sNetplayPendingStart = false;
        sNetplayStatus = "Idle";
        sNetplayTraversalCode.clear();
    }
}

bool NetplayConsumeStart(NetplayStartInfo* out_start)
{
    {
        std::lock_guard<std::mutex> lock(sNetplayMutex);
        if (!sNetplayPendingStart || out_start == nullptr) {
            return false;
        }
        *out_start = sNetplayStart;
        sNetplayPendingStart = false;
    }

    return true;
}

void NetplaySubmitLocalPad(std::uint32_t frame,
                           std::uint32_t player_index,
                           const void* pad,
                           std::size_t pad_size,
                           std::uint32_t local_clock_frame)
{
    if (pad == nullptr || pad_size == 0) {
        return;
    }

    const std::uint32_t clamped_pad_size = static_cast<std::uint32_t>(std::min(pad_size, kNetplayMaxPadBytes));
    {
        std::lock_guard<std::mutex> input_lock(sNetplayMutex);
        NetplayLocalInputSlot& local_slot = LocalInputSlot(frame, player_index);
        local_slot.has_input = true;
        local_slot.frame = frame;
        local_slot.pad_size = clamped_pad_size;
        std::memcpy(local_slot.pad, pad, clamped_pad_size);
    }

    std::lock_guard<std::mutex> lock(sNetplaySocketMutex);
    if (sNetplaySocket == kInvalidSocket || !sNetplayPeerValid) {
        NetplayDebugLog("S f=%u p=%u h=%08x b=%08x ok=0 why=nopeer\n",
                        frame,
                        player_index,
                        PadHash(pad, std::min(pad_size, kNetplayMaxPadBytes)),
                        PadHead(pad, std::min(pad_size, kNetplayMaxPadBytes)));
        return;
    }

    std::uint32_t sent_count = 0;
    std::uint32_t failed_count = 0;
    SendPendingLocalInputsLocked(player_index, local_clock_frame, &sent_count, &failed_count);

    if ((frame % 60) == 0 || failed_count != 0 || sent_count == 0) {
        NetplayDebugLog("S f=%u p=%u h=%08x b=%08x sent=%u fail=%u cap=%u\n",
                        frame,
                        player_index,
                        PadHash(pad, clamped_pad_size),
                        PadHead(pad, clamped_pad_size),
                        sent_count,
                        failed_count,
                        kNetplayMaxInputsPerPacketBurst);
    }
}

void NetplayResendLocalPads(std::uint32_t player_index, std::uint32_t local_clock_frame)
{
    std::lock_guard<std::mutex> lock(sNetplaySocketMutex);
    if (sNetplaySocket == kInvalidSocket || !sNetplayPeerValid) {
        return;
    }

    std::uint32_t sent_count = 0;
    std::uint32_t failed_count = 0;
    SendPendingLocalInputsLocked(player_index, local_clock_frame, &sent_count, &failed_count);
    if (failed_count != 0 || (kNetplayVerboseInputLog && sent_count != 0)) {
        NetplayDebugLog("SR p=%u clk=%u sent=%u fail=%u\n",
                        player_index,
                        local_clock_frame,
                        sent_count,
                        failed_count);
    }
}

bool NetplayGetLocalPad(std::uint32_t frame, std::uint32_t player_index, void* out_pad, std::size_t pad_size)
{
    if (out_pad == nullptr || pad_size == 0) {
        return false;
    }

    std::lock_guard<std::mutex> input_lock(sNetplayMutex);
    const NetplayLocalInputSlot& local_slot = LocalInputSlot(frame, player_index);
    if (!local_slot.has_input || local_slot.frame != frame) {
        return false;
    }

    std::memset(out_pad, 0, pad_size);
    std::memcpy(out_pad,
                local_slot.pad,
                std::min(pad_size, static_cast<std::size_t>(local_slot.pad_size)));
    return true;
}

void NetplaySubmitStateHash(std::uint32_t frame,
                            std::uint64_t state_hash,
                            std::uint64_t battle_hash,
                            std::uint64_t p0_hash,
                            std::uint64_t p1_hash)
{
    {
        std::lock_guard<std::mutex> lock(sNetplayMutex);
        NetplayHashSlot& slot = HashSlot(frame);
        if (slot.frame != frame) {
            slot = {};
            slot.frame = frame;
        }
        slot.has_local = true;
        slot.local_state = state_hash;
        slot.local_battle = battle_hash;
        slot.local_p0 = p0_hash;
        slot.local_p1 = p1_hash;
        if (slot.has_remote) {
            const bool mismatch =
                slot.remote_state != state_hash ||
                slot.remote_battle != battle_hash ||
                slot.remote_p0 != p0_hash ||
                slot.remote_p1 != p1_hash;
            if (mismatch || kNetplayVerboseInputLog) {
                NetplayDebugLog("HC f=%u mm=%u ls=%016llx rs=%016llx lb=%016llx rb=%016llx lp0=%016llx rp0=%016llx lp1=%016llx rp1=%016llx\n",
                                frame,
                                mismatch ? 1 : 0,
                                static_cast<unsigned long long>(state_hash),
                                static_cast<unsigned long long>(slot.remote_state),
                                static_cast<unsigned long long>(battle_hash),
                                static_cast<unsigned long long>(slot.remote_battle),
                                static_cast<unsigned long long>(p0_hash),
                                static_cast<unsigned long long>(slot.remote_p0),
                                static_cast<unsigned long long>(p1_hash),
                                static_cast<unsigned long long>(slot.remote_p1));
            }
            if (mismatch && !sNetplayLoggedFirstHashMismatch) {
                sNetplayLoggedFirstHashMismatch = true;
                NetplayDebugLog("D first=1 src=local f=%u ls=%016llx rs=%016llx lb=%016llx rb=%016llx lp0=%016llx rp0=%016llx lp1=%016llx rp1=%016llx\n",
                                frame,
                                static_cast<unsigned long long>(state_hash),
                                static_cast<unsigned long long>(slot.remote_state),
                                static_cast<unsigned long long>(battle_hash),
                                static_cast<unsigned long long>(slot.remote_battle),
                                static_cast<unsigned long long>(p0_hash),
                                static_cast<unsigned long long>(slot.remote_p0),
                                static_cast<unsigned long long>(p1_hash),
                                static_cast<unsigned long long>(slot.remote_p1));
            }
        }
    }

    NetplayHashPacket packet{};
    std::memcpy(packet.tag, "BNH1", 4);
    packet.magic = htonl(kNetplayMagic);
    packet.frame = htonl(frame);
    packet.state_hash = HostToNetwork64(state_hash);
    packet.battle_hash = HostToNetwork64(battle_hash);
    packet.p0_hash = HostToNetwork64(p0_hash);
    packet.p1_hash = HostToNetwork64(p1_hash);

    std::lock_guard<std::mutex> socket_lock(sNetplaySocketMutex);
    if (sNetplaySocket == kInvalidSocket || !sNetplayPeerValid) {
        return;
    }
    const int sent = sendto(sNetplaySocket,
                            reinterpret_cast<const char*>(&packet),
                            static_cast<int>(sizeof(packet)),
                            0,
                            reinterpret_cast<sockaddr*>(&sNetplayPeer),
                            sizeof(sNetplayPeer));
    if (!kNetplayVerboseInputLog && sent > 0) {
        return;
    }
    NetplayDebugLog("H f=%u s=%016llx b=%016llx p0=%016llx p1=%016llx ok=%u n=%d\n",
                    frame,
                    static_cast<unsigned long long>(state_hash),
                    static_cast<unsigned long long>(battle_hash),
                    static_cast<unsigned long long>(p0_hash),
                    static_cast<unsigned long long>(p1_hash),
                    sent > 0 ? 1 : 0,
                    sent);
}

bool NetplayGetRemotePad(std::uint32_t frame, std::uint32_t player_index, void* out_pad, std::size_t pad_size)
{
    if (out_pad == nullptr || pad_size == 0) {
        return false;
    }

    std::lock_guard<std::mutex> lock(sNetplayMutex);
    NetplayInputSlot& slot = InputSlot(frame, player_index);
    if (!slot.has_actual || slot.frame != frame) {
        if (kNetplayVerboseInputLog) {
            NetplayDebugLog("G f=%u p=%u hit=0 sf=%u ha=%u\n",
                            frame,
                            player_index,
                            slot.frame,
                            slot.has_actual ? 1 : 0);
        }
        return false;
    }
    std::memset(out_pad, 0, pad_size);
    std::memcpy(out_pad, slot.actual, std::min(pad_size, static_cast<std::size_t>(slot.pad_size)));
    if (kNetplayVerboseInputLog) {
        NetplayDebugLog("G f=%u p=%u hit=1 h=%08x b=%08x\n",
                        frame,
                        player_index,
                        PadHash(out_pad, pad_size),
                        PadHead(out_pad, pad_size));
    }
    return true;
}

bool NetplayGetLatestRemoteFrame(std::uint32_t player_index, std::uint32_t* out_frame)
{
    if (out_frame == nullptr) {
        return false;
    }

    std::lock_guard<std::mutex> lock(sNetplayMutex);
    player_index %= 2;
    if (!sNetplayHasContiguousRemoteFrame[player_index]) {
        return false;
    }
    *out_frame = sNetplayContiguousRemoteFrame[player_index];
    return true;
}

bool NetplayGetRemoteClockFrame(std::uint32_t player_index, std::uint32_t* out_frame)
{
    if (out_frame == nullptr) {
        return false;
    }

    std::lock_guard<std::mutex> lock(sNetplayMutex);
    player_index %= 2;
    if (!sNetplayHasRemoteClockFrame[player_index]) {
        return false;
    }
    *out_frame = sNetplayRemoteClockFrame[player_index];
    return true;
}

bool NetplayGetRemoteFrameAdvantage(std::uint32_t player_index, std::int32_t* out_advantage)
{
    if (out_advantage == nullptr) {
        return false;
    }

    std::lock_guard<std::mutex> lock(sNetplayMutex);
    player_index %= 2;
    if (!sNetplayHasRemoteFrameAdvantage[player_index]) {
        return false;
    }
    *out_advantage = sNetplayRemoteFrameAdvantage[player_index];
    return true;
}

void NetplayMarkPredictedPad(std::uint32_t frame, std::uint32_t player_index, const void* pad, std::size_t pad_size)
{
    if (pad == nullptr || pad_size == 0) {
        return;
    }

    std::lock_guard<std::mutex> lock(sNetplayMutex);
    NetplayInputSlot& slot = InputSlot(frame, player_index);
    if (slot.frame != frame) {
        slot = {};
        slot.frame = frame;
    }
    slot.has_prediction = true;
    slot.pad_size = static_cast<std::uint32_t>(std::min(pad_size, kNetplayMaxPadBytes));
    std::memcpy(slot.predicted, pad, slot.pad_size);
    if (kNetplayVerboseInputLog) {
        NetplayDebugLog("P f=%u p=%u h=%08x b=%08x\n",
                        frame,
                        player_index,
                        PadHash(pad, slot.pad_size),
                        PadHead(pad, slot.pad_size));
    }
}

bool NetplayConsumeMispredictFrame(std::uint32_t* out_frame)
{
    std::lock_guard<std::mutex> lock(sNetplayMutex);
    if (!sNetplayHasMispredict || out_frame == nullptr) {
        return false;
    }
    *out_frame = sNetplayMispredictFrame;
    sNetplayHasMispredict = false;
    NetplayDebugLog("M f=%u\n", *out_frame);
    return true;
}

void NetplayDebugLog(const char* fmt, ...)
{
#ifdef NDEBUG
    (void)fmt;
#else
    va_list args;
    va_start(args, fmt);
    DebugLogLine(fmt, args);
    va_end(args);
#endif
}

const char* NetplayGetStatus()
{
    std::lock_guard<std::mutex> lock(sNetplayMutex);
    static thread_local std::string status;
    status = sNetplayStatus;
    return status.c_str();
}

const char* NetplayGetTraversalCode()
{
    std::lock_guard<std::mutex> lock(sNetplayMutex);
    static thread_local std::string status_copy;
    status_copy = sNetplayTraversalCode;
    return status_copy.c_str();
}

std::uint32_t NetplayGetBoundPort()
{
    std::lock_guard<std::mutex> lock(sNetplayMutex);
    return sNetplayBoundPort;
}

bool NetplayGetLastPingMs(std::uint32_t* out_ping_ms)
{
    std::lock_guard<std::mutex> lock(sNetplayMutex);
    if (out_ping_ms != nullptr) {
        *out_ping_ms = sNetplayLastPingMs;
    }
    return sNetplayLastPingValid;
}

bool NetplayIsBusy()
{
    return sNetplayThread.joinable();
}

bool NetplayIsMatchActive()
{
    std::lock_guard<std::mutex> lock(sNetplayMutex);
    return sNetplayMatchActive;
}

} // namespace ssb64
