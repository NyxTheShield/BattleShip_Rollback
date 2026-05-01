#include "netplay_session.h"

#include "port_log.h"

#include <atomic>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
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

std::mutex sNetplayMutex;
std::thread sNetplayThread;
std::atomic_bool sNetplayStop{false};
std::string sNetplayStatus = "Idle";
std::uint32_t sNetplayBoundPort = kDefaultNetplayPorts[0];
bool sNetplayPendingStart = false;
NetplayStartInfo sNetplayStart{};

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
}

void SetBoundPort(std::uint32_t port)
{
    std::lock_guard<std::mutex> lock(sNetplayMutex);
    sNetplayBoundPort = port;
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

SocketHandle MakeUdpSocket()
{
    SocketHandle socket_handle = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (socket_handle != kInvalidSocket) {
        SetReceiveTimeout(socket_handle, 250);
    }
    return socket_handle;
}

bool BindHostSocket(SocketHandle socket_handle, std::uint32_t* out_port)
{
    for (std::uint32_t port : kDefaultNetplayPorts) {
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_ANY);
        address.sin_port = htons(static_cast<unsigned short>(port));

        if (bind(socket_handle, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0) {
            *out_port = port;
            return true;
        }
    }
    return false;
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

bool ParseStart(const char* message, NetplayStartInfo* out_start)
{
    unsigned int magic = 0;
    unsigned int p1 = 0;
    unsigned int p2 = 0;
    unsigned int stocks = 0;
    unsigned int delay = 0;

    if (std::sscanf(message, "BSNP1 START %x %u %u %u %u", &magic, &p1, &p2, &stocks, &delay) != 5) {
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
    return true;
}

void HostThread(std::uint32_t character, std::uint32_t stocks, std::uint32_t frame_delay)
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

    std::uint32_t bound_port = 0;
    if (!BindHostSocket(socket_handle, &bound_port)) {
        SetStatus("Host failed: no available port");
        CloseSocket(socket_handle);
        ShutdownSockets();
        return;
    }

    SetBoundPort(bound_port);
    SetStatus("Waiting for connection");
    port_log("SSB64 netplay: hosting on UDP port %u\n", bound_port);

    while (!sNetplayStop.load()) {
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

        std::uint32_t remote_character = 0;
        std::uint32_t remote_delay = 0;
        if (!ParseJoin(buffer, &remote_character, &remote_delay)) {
            continue;
        }

        NetplayStartInfo start{};
        start.p1_character = ClampCharacter(character);
        start.p2_character = remote_character;
        start.stocks = ClampStocks(stocks);
        start.frame_delay = std::max(ClampDelay(frame_delay), remote_delay);
        start.local_player_index = 0;

        char reply[128]{};
        std::snprintf(reply, sizeof(reply), "BSNP1 START %08x %u %u %u %u",
                      kNetplayMagic,
                      start.p1_character,
                      start.p2_character,
                      start.stocks,
                      start.frame_delay);
        for (int attempt = 0; attempt < 8 && !sNetplayStop.load(); attempt++) {
            sendto(socket_handle, reply, static_cast<int>(std::strlen(reply)), 0,
                   reinterpret_cast<sockaddr*>(&peer_address), peer_length);
            std::this_thread::sleep_for(std::chrono::milliseconds(30));
        }

        SetPendingStart(start);
        SetStatus("Match synced; starting");
        port_log("SSB64 netplay: host synced p1=%u p2=%u stocks=%u delay=%u\n",
                 start.p1_character, start.p2_character, start.stocks, start.frame_delay);
        break;
    }

    CloseSocket(socket_handle);
    ShutdownSockets();
}

void JoinThread(std::string ip, std::uint32_t port, std::uint32_t character, std::uint32_t frame_delay)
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
    host_address.sin_family = AF_INET;
    host_address.sin_port = htons(static_cast<unsigned short>(port));
    if (inet_pton(AF_INET, ip.c_str(), &host_address.sin_addr) != 1) {
        SetStatus("Join failed: invalid IP");
        CloseSocket(socket_handle);
        ShutdownSockets();
        return;
    }

    SetBoundPort(port);
    SetStatus("Waiting for connection");
    port_log("SSB64 netplay: joining %s:%u\n", ip.c_str(), port);

    char join_message[128]{};
    std::snprintf(join_message, sizeof(join_message), "BSNP1 JOIN %08x %u %u",
                  kNetplayMagic,
                  ClampCharacter(character),
                  ClampDelay(frame_delay));

    while (!sNetplayStop.load()) {
        sendto(socket_handle, join_message, static_cast<int>(std::strlen(join_message)), 0,
               reinterpret_cast<sockaddr*>(&host_address), sizeof(host_address));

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
            continue;
        }
        buffer[received] = '\0';

        NetplayStartInfo start{};
        if (!ParseStart(buffer, &start)) {
            continue;
        }

        SetPendingStart(start);
        SetStatus("Match synced; starting");
        port_log("SSB64 netplay: join synced p1=%u p2=%u stocks=%u delay=%u\n",
                 start.p1_character, start.p2_character, start.stocks, start.frame_delay);
        break;
    }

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

bool NetplayStartHost(std::uint32_t character, std::uint32_t stocks, std::uint32_t frame_delay)
{
    StopThread();
    {
        std::lock_guard<std::mutex> lock(sNetplayMutex);
        sNetplayPendingStart = false;
        sNetplayStatus = "Starting host";
        sNetplayBoundPort = kDefaultNetplayPorts[0];
    }
    sNetplayThread = std::thread(HostThread, character, stocks, frame_delay);
    return true;
}

bool NetplayStartJoin(const char* ip, std::uint32_t port, std::uint32_t character, std::uint32_t frame_delay)
{
    if (ip == nullptr || ip[0] == '\0') {
        SetStatus("Join failed: missing IP");
        return false;
    }
    StopThread();
    {
        std::lock_guard<std::mutex> lock(sNetplayMutex);
        sNetplayPendingStart = false;
        sNetplayStatus = "Starting join";
        sNetplayBoundPort = port;
    }
    sNetplayThread = std::thread(JoinThread, std::string(ip), port, character, frame_delay);
    return true;
}

void NetplayStopSession()
{
    StopThread();
    SetStatus("Idle");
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

    if (sNetplayThread.joinable()) {
        sNetplayThread.join();
    }
    return true;
}

const char* NetplayGetStatus()
{
    std::lock_guard<std::mutex> lock(sNetplayMutex);
    static thread_local std::string status;
    status = sNetplayStatus;
    return status.c_str();
}

std::uint32_t NetplayGetBoundPort()
{
    std::lock_guard<std::mutex> lock(sNetplayMutex);
    return sNetplayBoundPort;
}

bool NetplayIsBusy()
{
    return sNetplayThread.joinable();
}

} // namespace ssb64
