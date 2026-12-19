#ifndef PODIUM_PLATFORM_PORTABLE_OS_H
#define PODIUM_PLATFORM_PORTABLE_OS_H

// POSIX/Win32 shims so the emulator core builds unmodified on Windows
// (via PODIUM_WIN32, implied by _WIN32) as well as on the Unix-like hosts.

#if defined(_WIN32) || defined(PODIUM_WIN32)
#define PODIUM_ON_WINDOWS 1

#define WIN32_LEAN_AND_MEAN
#define NOGDI
#include <windows.h>

#include <fcntl.h>
#include <io.h>
#include <sys/stat.h>
#include <sys/types.h>

using pthread_mutex_t = SRWLOCK;

inline void pthread_mutex_init(pthread_mutex_t* mutex, void* /*attr*/) {
    InitializeSRWLock(mutex);
}
inline void pthread_mutex_destroy(pthread_mutex_t* /*mutex*/) {}
inline void pthread_mutex_lock(pthread_mutex_t* mutex) { AcquireSRWLockExclusive(mutex); }
inline void pthread_mutex_unlock(pthread_mutex_t* mutex) { ReleaseSRWLockExclusive(mutex); }

namespace win32 {

inline void* mmap_any(size_t length) {
    void* pointer = VirtualAlloc(nullptr, length, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    return pointer;
}
inline void* mmap_fixed(void* address, size_t length) {
    return VirtualAlloc(address, length, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
}
inline void munmap_any(void* pointer, size_t /*length*/) {
    if (pointer) VirtualFree(pointer, 0, MEM_RELEASE);
}
inline int msync_all(void* pointer, size_t length) {
    return FlushViewOfFile(pointer, length) ? 0 : -1;
}
inline int fsync_fd(int fd) { return fd >= 0 ? _commit(fd) : -1; }

} // namespace win32

#else // !PODIUM_ON_WINDOWS

#define PODIUM_ON_WINDOWS 0

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#include <pthread.h>

#endif

#endif
