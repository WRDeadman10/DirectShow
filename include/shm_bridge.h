#pragma once

#include <windows.h>
#include <string>
#include <vector>

#include "config_manager.h"

#define LANCAM_SHM_NAME L"Local\\LanCamSharedMemory_Video"
#define LANCAM_SHM_MUTEX L"Local\\LanCamSharedMemory_Mutex"
#define LANCAM_SHM_HEADER_MAGIC 0x4C43414D // "LCAM"

#pragma pack(push, 1)
struct LanCamShmHeader {
    DWORD magic;          // 0x4C43414D
    DWORD version;        // 2
    DWORD width;          // e.g. 1280
    DWORD height;         // e.g. 720
    DWORD format;         // 1 = BGR24
    DWORD dataSize;       // width * height * 3
    ULONGLONG frameIndex; // monotonic counter
    ULONGLONG timestamp;  // GetTickCount64() ms
    volatile LONG sequence; // even = stable, odd = writer active
};
#pragma pack(pop)

// Max supported resolution: 1920x1080x3 bytes + header (~6.2 MB)
#define LANCAM_SHM_MAX_SIZE (sizeof(LanCamShmHeader) + (1920 * 1080 * 3))

inline std::wstring GetLanCamShmFilePath(bool createDir) {
    std::wstring dir = GetLanCamMachineDir(createDir);
    if (dir.empty()) {
        return L"";
    }
    return dir + L"\\vcam_shm.bin";
}

class LanCamShmReader {
public:
    LanCamShmReader() : m_hFile(INVALID_HANDLE_VALUE), m_hMapFile(NULL), m_pBuf(NULL) {}

    ~LanCamShmReader() {
        Close();
    }

    bool Open() {
        if (m_pBuf) return true;

        std::wstring shmPath = GetLanCamShmFilePath(false);
        if (!shmPath.empty()) {
            m_hFile = CreateFileW(
                shmPath.c_str(),
                GENERIC_READ,
                FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                NULL,
                OPEN_EXISTING,
                FILE_ATTRIBUTE_NORMAL,
                NULL
            );
            if (m_hFile != INVALID_HANDLE_VALUE) {
                m_hMapFile = CreateFileMappingW(m_hFile, NULL, PAGE_READONLY, 0, 0, NULL);
                if (m_hMapFile) {
                    m_pBuf = MapViewOfFile(m_hMapFile, FILE_MAP_READ, 0, 0, LANCAM_SHM_MAX_SIZE);
                    if (m_pBuf) {
                        return true;
                    }
                    CloseHandle(m_hMapFile);
                    m_hMapFile = NULL;
                }
                CloseHandle(m_hFile);
                m_hFile = INVALID_HANDLE_VALUE;
            }
        }

        // Fallback to session-local named mapping if file-backed map is unavailable
        m_hMapFile = OpenFileMappingW(FILE_MAP_READ, FALSE, LANCAM_SHM_NAME);
        if (!m_hMapFile) return false;

        m_pBuf = MapViewOfFile(m_hMapFile, FILE_MAP_READ, 0, 0, LANCAM_SHM_MAX_SIZE);
        if (!m_pBuf) {
            CloseHandle(m_hMapFile);
            m_hMapFile = NULL;
            return false;
        }

        return true;
    }

    void Close() {
        if (m_pBuf) {
            UnmapViewOfFile(m_pBuf);
            m_pBuf = NULL;
        }
        if (m_hMapFile) {
            CloseHandle(m_hMapFile);
            m_hMapFile = NULL;
        }
        if (m_hFile != INVALID_HANDLE_VALUE) {
            CloseHandle(m_hFile);
            m_hFile = INVALID_HANDLE_VALUE;
        }
    }

    bool ReadLatestFrame(std::vector<BYTE>& outRgb, int& outWidth, int& outHeight, ULONGLONG& inOutFrameIndex) {
        if (!m_pBuf && !Open()) {
            return false;
        }

        const volatile LanCamShmHeader* pHeader = reinterpret_cast<const volatile LanCamShmHeader*>(m_pBuf);
        for (int attempt = 0; attempt < 2; ++attempt) {
            LONG seq1 = pHeader->sequence;
            if ((seq1 & 1) != 0) {
                continue;
            }
            MemoryBarrier();

            DWORD magic = pHeader->magic;
            DWORD width = pHeader->width;
            DWORD height = pHeader->height;
            DWORD dataSize = pHeader->dataSize;
            ULONGLONG frameIndex = pHeader->frameIndex;
            ULONGLONG timestamp = pHeader->timestamp;

            if (magic != LANCAM_SHM_HEADER_MAGIC || dataSize == 0 || width == 0 || height == 0) {
                return false;
            }
            if (dataSize > (1920 * 1080 * 3)) {
                return false;
            }
            if (frameIndex == inOutFrameIndex) {
                return false;
            }
            if ((GetTickCount64() - timestamp) > 3000ULL) {
                return false;
            }

            if (outRgb.size() != dataSize) {
                outRgb.resize(dataSize);
            }

            const BYTE* pPixelData = reinterpret_cast<const BYTE*>(m_pBuf) + sizeof(LanCamShmHeader);
            CopyMemory(outRgb.data(), pPixelData, dataSize);
            MemoryBarrier();

            LONG seq2 = pHeader->sequence;
            if (seq1 == seq2) {
                outWidth = (int)width;
                outHeight = (int)height;
                inOutFrameIndex = frameIndex;
                return true;
            }
        }
        return false;
    }

private:
    HANDLE m_hFile;
    HANDLE m_hMapFile;
    LPVOID m_pBuf;
};

class LanCamShmWriter {
public:
    LanCamShmWriter() : m_hFile(INVALID_HANDLE_VALUE), m_hMapFile(NULL), m_pBuf(NULL), m_frameCounter(0) {}

    ~LanCamShmWriter() {
        Close();
    }

    bool Create() {
        if (m_pBuf) return true;

        std::wstring shmPath = GetLanCamShmFilePath(true);
        if (!shmPath.empty()) {
            m_hFile = CreateFileW(
                shmPath.c_str(),
                GENERIC_READ | GENERIC_WRITE,
                FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                NULL,
                OPEN_ALWAYS,
                FILE_ATTRIBUTE_NORMAL,
                NULL
            );
            if (m_hFile != INVALID_HANDLE_VALUE) {
                LARGE_INTEGER liSize;
                liSize.QuadPart = (LONGLONG)LANCAM_SHM_MAX_SIZE;
                if (SetFilePointerEx(m_hFile, liSize, NULL, FILE_BEGIN) && SetEndOfFile(m_hFile)) {
                    m_hMapFile = CreateFileMappingW(
                        m_hFile,
                        NULL,
                        PAGE_READWRITE,
                        0,
                        (DWORD)LANCAM_SHM_MAX_SIZE,
                        NULL
                    );
                    if (m_hMapFile) {
                        m_pBuf = MapViewOfFile(m_hMapFile, FILE_MAP_ALL_ACCESS, 0, 0, LANCAM_SHM_MAX_SIZE);
                        if (m_pBuf) {
                            return true;
                        }
                        CloseHandle(m_hMapFile);
                        m_hMapFile = NULL;
                    }
                }
                CloseHandle(m_hFile);
                m_hFile = INVALID_HANDLE_VALUE;
            }
        }

        // Fallback to session-local named mapping
        m_hMapFile = CreateFileMappingW(
            INVALID_HANDLE_VALUE,
            NULL,
            PAGE_READWRITE,
            0,
            (DWORD)LANCAM_SHM_MAX_SIZE,
            LANCAM_SHM_NAME
        );
        if (!m_hMapFile) return false;

        m_pBuf = MapViewOfFile(m_hMapFile, FILE_MAP_ALL_ACCESS, 0, 0, LANCAM_SHM_MAX_SIZE);
        if (!m_pBuf) {
            CloseHandle(m_hMapFile);
            m_hMapFile = NULL;
            return false;
        }

        return true;
    }

    void Close() {
        if (m_pBuf) {
            UnmapViewOfFile(m_pBuf);
            m_pBuf = NULL;
        }
        if (m_hMapFile) {
            CloseHandle(m_hMapFile);
            m_hMapFile = NULL;
        }
        if (m_hFile != INVALID_HANDLE_VALUE) {
            CloseHandle(m_hFile);
            m_hFile = INVALID_HANDLE_VALUE;
        }
    }

    bool WriteFrame(int width, int height, const BYTE* pBgrData, DWORD dataSize) {
        if (!m_pBuf && !Create()) return false;
        if (dataSize == 0 || dataSize > (1920 * 1080 * 3) || !pBgrData) return false;

        LanCamShmHeader* pHeader = reinterpret_cast<LanCamShmHeader*>(m_pBuf);
        LONG seq = InterlockedIncrement(&pHeader->sequence);
        if ((seq & 1) == 0) {
            seq = InterlockedIncrement(&pHeader->sequence);
        }
        MemoryBarrier();

        pHeader->magic = LANCAM_SHM_HEADER_MAGIC;
        pHeader->version = 2;
        pHeader->width = (DWORD)width;
        pHeader->height = (DWORD)height;
        pHeader->format = 1; // BGR24
        pHeader->dataSize = dataSize;
        pHeader->frameIndex = ++m_frameCounter;
        pHeader->timestamp = GetTickCount64();

        BYTE* pPixelDest = reinterpret_cast<BYTE*>(m_pBuf) + sizeof(LanCamShmHeader);
        CopyMemory(pPixelDest, pBgrData, dataSize);

        MemoryBarrier();
        InterlockedIncrement(&pHeader->sequence);
        return true;
    }

private:
    HANDLE m_hFile;
    HANDLE m_hMapFile;
    LPVOID m_pBuf;
    ULONGLONG m_frameCounter;
};

