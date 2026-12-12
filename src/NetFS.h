#pragma once

#include <Arduino.h>
#include <FS.h>
#include <FSImpl.h>
#include <WiFi.h>
#include <memory>

#define U9FS_CHUNK_SIZE 2048
#define U9FS_MAX_PATH   128

class NetFSImpl;

class NetFileImpl : public fs::FileImpl {
public:
    NetFileImpl(NetFSImpl* fs, const char* path, uint16_t handle, uint32_t size, bool isDir, uint8_t flags);

    ~NetFileImpl() override;

    size_t write(const uint8_t* buf, size_t size) override;
    size_t read(uint8_t* buf, size_t size) override;
    void flush() override {}
    bool seek(uint32_t pos, SeekMode mode) override;
    size_t position() const override { return _pos; }
    size_t size() const override { return _size; }
    void close() override;
    time_t getLastWrite() override { return 0; }
    const char* path() const override { return _path; }
    const char* name() const override;
    boolean isDirectory(void) override { return _isDir; }
    fs::FileImplPtr openNextFile(const char* mode) override;
    void rewindDirectory(void) override { _dirIndex = 0; }
    bool setBufferSize(size_t size) override { (void)size; return true; }
    boolean seekDir(long position) override;
    String getNextFileName(void) override;
    String getNextFileName(bool* isDir) override;
    operator bool() override { return _valid; }

private:
    NetFSImpl* _fs;
    uint16_t   _handle;
    uint32_t   _pos;
    uint32_t   _size;
    uint32_t   _dirIndex;
    uint8_t    _flags;
    bool       _isDir;
    bool       _valid;
    char       _path[U9FS_MAX_PATH];
};

class NetFSImpl : public fs::FSImpl {
public:
    NetFSImpl();

    bool begin(const char* host, uint16_t port = 9000);
    void end();
    bool isConnected();

    fs::FileImplPtr open(const char* path, const char* mode, const bool create) override;
    bool exists(const char* path) override;
    bool rename(const char* pathFrom, const char* pathTo) override;
    bool remove(const char* path) override;
    bool mkdir(const char* path) override;
    bool rmdir(const char* path) override;

    bool rpc(uint8_t op, uint8_t flags, uint16_t handle, uint32_t offset,
             uint32_t reqLen, const void* txData, uint32_t txLen,
             uint32_t* outStatus, uint32_t* outValue, uint32_t* outExtra,
             void* rxBuf = nullptr, uint32_t rxCap = 0);

    uint32_t* alignedBuffer() { return _ioBuf; }

private:
    bool ensureConnected();
    bool readExact(uint8_t* dst, size_t len);

    WiFiClient _client;
    char       _host[64];
    uint16_t   _port;
    uint32_t   _ioBuf[U9FS_CHUNK_SIZE / 4];
};

extern fs::FS NetFS;
bool mountNetFS(const char* host, uint16_t port = 9000);
