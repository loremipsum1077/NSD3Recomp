// The Windows definitions behind src/compat/win32/d3_posix.h.
#ifdef _WIN32
#include <windows.h>
#include <bcrypt.h>
#include <io.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Test only, off unless set (issue 304): D3_TEST_UNCACHED=1 reads files the game only reads
// past the Windows file cache, as on a first visit to an area, and D3_TEST_READ_MS=<ms> adds
// that long to every read, as a slow drive would. Never set in a release.
typedef struct
{
    ULONG Attributes;
    ACCESS_MASK GrantedAccess;
    ULONG HandleCount;
    ULONG PointerCount;
    ULONG Reserved[10];
} TestObjectInfo;

static int s_testUncached = -1;
static DWORD s_testReadMs;
static SRWLOCK s_testLock = SRWLOCK_INIT;
static struct { HANDLE file; HANDLE raw; DWORD volume, high, low; } s_testHandles[512];

static void TestSettings(void)
{
    if (s_testUncached >= 0)
    {
        return;
    }
    const char * u = getenv("D3_TEST_UNCACHED");
    const char * ms = getenv("D3_TEST_READ_MS");
    s_testReadMs = ms ? (DWORD)atoi(ms) : 0;
    s_testUncached = u && *u && *u != '0';
    if (s_testUncached || s_testReadMs)
    {
        fprintf(stderr, "test: reads %s the file cache, %lu ms added to each\n", s_testUncached ? "bypass" : "use",
                (unsigned long)s_testReadMs);
    }
}

// A second handle on the same file that skips the cache, or none for a file the game writes.
// Windows reuses handle values, so each one is matched to the file it was opened on.
static HANDLE TestRawHandle(HANDLE file)
{
    BY_HANDLE_FILE_INFORMATION id;
    if (!GetFileInformationByHandle(file, &id))
    {
        return INVALID_HANDLE_VALUE;
    }
    AcquireSRWLockExclusive(&s_testLock);
    HANDLE raw = INVALID_HANDLE_VALUE;
    size_t slot = ((size_t)file >> 2) % 512;
    for (size_t i = 0; i < 512; i++, slot = (slot + 1) % 512)
    {
        const int same = s_testHandles[slot].file == file;
        if (same && s_testHandles[slot].volume == id.dwVolumeSerialNumber && s_testHandles[slot].high == id.nFileIndexHigh &&
            s_testHandles[slot].low == id.nFileIndexLow)
        {
            raw = s_testHandles[slot].raw;
            break;
        }
        if (same || !s_testHandles[slot].file)
        {
            if (same && s_testHandles[slot].raw != INVALID_HANDLE_VALUE)
            {
                CloseHandle(s_testHandles[slot].raw);
            }
            typedef LONG(WINAPI * Query)(HANDLE, int, void *, ULONG, ULONG *);
            static Query query;
            if (!query)
            {
                query = (Query)(void *)GetProcAddress(GetModuleHandleA("ntdll.dll"), "NtQueryObject");
            }
            TestObjectInfo info = {0};
            if (query && query(file, 0, &info, sizeof info, NULL) == 0 && !(info.GrantedAccess & (FILE_WRITE_DATA | FILE_APPEND_DATA)))
            {
                raw = ReOpenFile(file, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, FILE_FLAG_NO_BUFFERING);
            }
            s_testHandles[slot].file = file;
            s_testHandles[slot].raw = raw;
            s_testHandles[slot].volume = id.dwVolumeSerialNumber;
            s_testHandles[slot].high = id.nFileIndexHigh;
            s_testHandles[slot].low = id.nFileIndexLow;
            break;
        }
    }
    ReleaseSRWLockExclusive(&s_testLock);
    return raw;
}

// Reads whole 4 KB sectors into a buffer of this thread's and copies out the bytes asked for.
static long long TestReadRaw(HANDLE raw, void * buf, size_t count, long long offset)
{
    static __thread char * bounce;
    static __thread size_t bounceSize;
    const long long start = offset & ~4095LL;
    const size_t span = (size_t)(((offset + (long long)count + 4095) & ~4095LL) - start);
    if (span > bounceSize)
    {
        if (bounce)
        {
            VirtualFree(bounce, 0, MEM_RELEASE);
        }
        bounce = (char *)VirtualAlloc(NULL, span, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        bounceSize = bounce ? span : 0;
        if (!bounce)
        {
            return -1;
        }
    }
    OVERLAPPED at = {0};
    DWORD done = 0;
    at.Offset = (DWORD)start;
    at.OffsetHigh = (DWORD)(start >> 32);
    if (!ReadFile(raw, bounce, (DWORD)span, &done, &at))
    {
        return GetLastError() == ERROR_HANDLE_EOF ? 0 : -1;
    }
    const size_t skip = (size_t)(offset - start);
    if (done <= skip)
    {
        return 0;
    }
    size_t got = done - skip;
    if (got > count)
    {
        got = count;
    }
    memcpy(buf, bounce + skip, got);
    return (long long)got;
}

long long d3_pread(int fd, void * buf, size_t count, long long offset)
{
    HANDLE file = (HANDLE)_get_osfhandle(fd);
    TestSettings();
    if (s_testReadMs)
    {
        Sleep(s_testReadMs);
    }
    if (s_testUncached && count)
    {
        HANDLE raw = TestRawHandle(file);
        if (raw != INVALID_HANDLE_VALUE)
        {
            return TestReadRaw(raw, buf, count, offset);
        }
    }
    OVERLAPPED at = {0};
    DWORD done = 0;
    at.Offset = (DWORD)offset;
    at.OffsetHigh = (DWORD)(offset >> 32);
    if (!ReadFile(file, buf, (DWORD)count, &done, &at))
    {
        return GetLastError() == ERROR_HANDLE_EOF ? 0 : -1;
    }
    return done;
}

long long d3_pwrite(int fd, const void * buf, size_t count, long long offset)
{
    HANDLE file = (HANDLE)_get_osfhandle(fd);
    OVERLAPPED at = {0};
    DWORD done = 0;
    at.Offset = (DWORD)offset;
    at.OffsetHigh = (DWORD)(offset >> 32);
    return WriteFile(file, buf, (DWORD)count, &done, &at) ? (long long)done : -1;
}

void arc4random_buf(void * buf, size_t count)
{
    BCryptGenRandom(NULL, (PUCHAR)buf, (ULONG)count, BCRYPT_USE_SYSTEM_PREFERRED_RNG);
}
#endif

#ifdef _WIN32
void * mmap(void * addr, size_t length, int prot, int flags, int fd, long long offset)
{
    (void)addr; (void)prot; (void)flags; (void)offset;
    if (fd != -1)
    {
        return (void *)-1;
    }
    void * p = VirtualAlloc(NULL, length, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    return p ? p : (void *)-1;
}

int munmap(void * addr, size_t length)
{
    (void)length;
    return VirtualFree(addr, 0, MEM_RELEASE) ? 0 : -1;
}
#endif
