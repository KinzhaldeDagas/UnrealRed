#pragma once
#if PLATFORM_MAC
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <fcntl.h>
#include <cerrno>
#include <cstring>
#include <string>

// Nonblocking, same-user IPC only. This connection owns a presentation lease,
// never the already-running DK2VR process or its USB/display session.
namespace RedFactionVRSocket
{
    inline void Close(int& Descriptor)
    {
        if (Descriptor >= 0) { shutdown(Descriptor, SHUT_RDWR); close(Descriptor); Descriptor = -1; }
    }
    inline int Connect(const char* Path)
    {
        sockaddr_un Address{}; Address.sun_family = AF_UNIX;
        if (strlen(Path) >= sizeof(Address.sun_path)) return -1;
        strcpy(Address.sun_path, Path); Address.sun_len = sizeof(Address);
        int FD = socket(AF_UNIX, SOCK_STREAM, 0);
        if (FD < 0) return -1;
        fcntl(FD, F_SETFD, FD_CLOEXEC); fcntl(FD, F_SETFL, O_NONBLOCK);
        int Yes = 1; setsockopt(FD, SOL_SOCKET, SO_NOSIGPIPE, &Yes, sizeof(Yes));
        uid_t User = 0; gid_t Group = 0;
        if (connect(FD, reinterpret_cast<sockaddr*>(&Address), sizeof(Address)) != 0 ||
            getpeereid(FD, &User, &Group) != 0 || User != geteuid()) { Close(FD); return -1; }
        return FD;
    }
    inline bool Write(int FD, const char* Data, int Length)
    { return FD >= 0 && send(FD, Data, Length, 0) == Length; }
    inline std::string Read(int FD, bool& Closed)
    {
        std::string Result; char Buffer[4096];
        while (Result.size() < 65536)
        {
            const auto Count = recv(FD, Buffer, sizeof(Buffer), 0);
            if (Count > 0) Result.append(Buffer, Count);
            else if (Count == 0) { Closed = true; break; }
            else if (errno == EINTR) continue;
            else { if (errno != EAGAIN && errno != EWOULDBLOCK) Closed = true; break; }
        }
        return Result;
    }
}
#endif
