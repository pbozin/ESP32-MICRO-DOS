#include "NetFS.h"
#include <cstring>

namespace {
constexpr uint8_t OP_OPEN    = 0x01;
constexpr uint8_t OP_READ    = 0x02;
constexpr uint8_t OP_WRITE   = 0x03;
constexpr uint8_t OP_STAT    = 0x04;
constexpr uint8_t OP_READDIR = 0x05;
constexpr uint8_t OP_MKDIR   = 0x06;
constexpr uint8_t OP_UNLINK  = 0x07;
constexpr uint8_t OP_RENAME  = 0x08;
constexpr uint8_t OP_CLOSE   = 0x09;

constexpr uint8_t FLAG_READ   = 0x01;
constexpr uint8_t FLAG_WRITE  = 0x02;
constexpr uint8_t FLAG_CREATE = 0x04;
constexpr uint8_t FLAG_TRUNC  = 0x08;
constexpr uint8_t FLAG_APPEND = 0x10;

struct __attribute__((packed)) U9ReqHdr {
    char     magic[4];
    uint8_t  op;
    uint8_t  flags;
    uint16_t handle;
    uint32_t offset;
    uint32_t length;
};

struct __attribute__((packed)) U9RespHdr {
    uint32_t status;
    uint32_t value;
    uint32_t extra;
};

uint8_t parseOpenFlags(const char* mode, bool create) {
    uint8_t flags = 0;
    if (!mode) return FLAG_READ;
    if (strchr(mode, 'r')) flags |= FLAG_READ;
    if (strchr(mode, 'w')) flags |= (FLAG_WRITE | FLAG_CREATE | FLAG_TRUNC);
    if (strchr(mode, 'a')) flags |= (FLAG_WRITE | FLAG_CREATE | FLAG_APPEND);
    if (strchr(mode, '+')) flags |= (FLAG_READ | FLAG_WRITE);
    if (create)            flags |= FLAG_CREATE;
    if (flags == 0)        flags = FLAG_READ;
    return flags;
}
} // namespace

static std::shared_ptr<NetFSImpl> s_netFsImpl = std::make_shared<NetFSImpl>();
fs::FS NetFS(s_netFsImpl);

bool mountNetFS(const char* host, uint16_t port) {
    return s_netFsImpl->begin(host, port);
}

// ---------------------------------------------------------------------------
// NetFSImpl
// ---------------------------------------------------------------------------

NetFSImpl::NetFSImpl() : _port(9000) {
    _host[0] = '\0';
}

bool NetFSImpl::begin(const char* host, uint16_t port) {
    if (!host || host[0] == '\0') return false;
    strncpy(_host, host, sizeof(_host) - 1);
    _host[sizeof(_host) - 1] = '\0';
    _port = port;
    return ensureConnected();
}

void NetFSImpl::end() {
    if (_client.connected()) {
        _client.stop();
    }
}

bool NetFSImpl::isConnected() {
    return _client.connected();
}

bool NetFSImpl::ensureConnected() {
    if (_client.connected()) return true;
    if (_host[0] == '\0' || WiFi.status() != WL_CONNECTED) return false;
    _client.stop();
    if (!_client.connect(_host, _port, 1500)) {
        return false;
    }
    _client.setNoDelay(true);
    return true;
}

bool NetFSImpl::readExact(uint8_t* dst, size_t len) {
    size_t got = 0;
    uint32_t startMs = millis();
    while (got < len) {
        int avail = _client.available();
        if (avail > 0) {
            int r = _client.read(dst + got, len - got);
            if (r > 0) {
                got += static_cast<size_t>(r);
                startMs = millis();
                continue;
            }
        }
        if (!_client.connected() && _client.available() == 0) {
            return false;
        }
        if (millis() - startMs > 3000) {
            _client.stop();
            return false;
        }
        delay(1);
    }
    return true;
}

bool NetFSImpl::rpc(uint8_t op, uint8_t flags, uint16_t handle, uint32_t offset,
                    uint32_t reqLen, const void* txData, uint32_t txLen,
                    uint32_t* outStatus, uint32_t* outValue, uint32_t* outExtra,
                    void* rxBuf, uint32_t rxCap) {
    if (!ensureConnected()) return false;

    U9ReqHdr req;
    memcpy(req.magic, "U9FS", 4);
    req.op     = op;
    req.flags  = flags;
    req.handle = handle;
    req.offset = offset;
    req.length = reqLen;

    if (_client.write(reinterpret_cast<const uint8_t*>(&req), sizeof(req)) != sizeof(req)) {
        _client.stop();
        return false;
    }
    if (txLen > 0 && txData != nullptr) {
        if (_client.write(reinterpret_cast<const uint8_t*>(txData), txLen) != txLen) {
            _client.stop();
            return false;
        }
    }

    U9RespHdr resp;
    if (!readExact(reinterpret_cast<uint8_t*>(&resp), sizeof(resp))) {
        return false;
    }

    if (outStatus) *outStatus = resp.status;
    if (outValue)  *outValue  = resp.value;
    if (outExtra)  *outExtra  = resp.extra;

    if (resp.status == 0 && rxBuf && rxCap > 0) {
        uint32_t rxLen = 0;
        if (op == OP_READ) {
            rxLen = resp.value;
        } else if (op == OP_READDIR) {
            rxLen = resp.extra & 0x7FFFFFFF;
        }

        if (rxLen > rxCap) {
            _client.stop();
            return false;
        }
        if (rxLen > 0 && !readExact(static_cast<uint8_t*>(rxBuf), rxLen)) {
            return false;
        }
    }
    return true;
}

fs::FileImplPtr NetFSImpl::open(const char* path, const char* mode, const bool create) {
    const char* cleanPath = (path && path[0] != '\0') ? path : "/";
    uint8_t flags = parseOpenFlags(mode, create);
    uint32_t status = 1, value = 0, extra = 0;
    uint32_t pathLen = strlen(cleanPath) + 1;

    if (!rpc(OP_OPEN, flags, 0, 0, pathLen, cleanPath, pathLen, &status, &value, &extra)) {
        return fs::FileImplPtr();
    }
    if (status != 0) {
        return fs::FileImplPtr();
    }

    bool isDir = (value == 0 && extra == 1);
    uint16_t handle = isDir ? 0 : static_cast<uint16_t>(value);
    uint32_t size   = isDir ? 0 : extra;

    return fs::FileImplPtr(new NetFileImpl(this, cleanPath, handle, size, isDir, flags));

}

bool NetFSImpl::exists(const char* path) {
    const char* cleanPath = (path && path[0] != '\0') ? path : "/";
    uint32_t status = 1;
    uint32_t pathLen = strlen(cleanPath) + 1;
    if (!rpc(OP_STAT, 0, 0, 0, pathLen, cleanPath, pathLen, &status, nullptr, nullptr)) {
        return false;
    }
    return status == 0;
}

bool NetFSImpl::rename(const char* pathFrom, const char* pathTo) {
    if (!pathFrom || !pathTo) return false;
    size_t len1 = strlen(pathFrom) + 1;
    size_t len2 = strlen(pathTo) + 1;
    uint32_t totalLen = static_cast<uint32_t>(len1 + len2);
    if (totalLen > U9FS_CHUNK_SIZE) return false;

    uint8_t* buf = reinterpret_cast<uint8_t*>(_ioBuf);
    memcpy(buf, pathFrom, len1);
    memcpy(buf + len1, pathTo, len2);

    uint32_t status = 1;
    if (!rpc(OP_RENAME, 0, 0, 0, totalLen, buf, totalLen, &status, nullptr, nullptr)) {
        return false;
    }
    return status == 0;
}

bool NetFSImpl::remove(const char* path) {
    if (!path) return false;
    uint32_t status = 1;
    uint32_t pathLen = strlen(path) + 1;
    if (!rpc(OP_UNLINK, 0, 0, 0, pathLen, path, pathLen, &status, nullptr, nullptr)) {
        return false;
    }
    return status == 0;
}

bool NetFSImpl::mkdir(const char* path) {
    if (!path) return false;
    uint32_t status = 1;
    uint32_t pathLen = strlen(path) + 1;
    if (!rpc(OP_MKDIR, 0, 0, 0, pathLen, path, pathLen, &status, nullptr, nullptr)) {
        return false;
    }
    return status == 0;
}

bool NetFSImpl::rmdir(const char* path) {
    return remove(path);
}

// ---------------------------------------------------------------------------
// NetFileImpl
// ---------------------------------------------------------------------------

NetFileImpl::NetFileImpl(NetFSImpl* fs, const char* path, uint16_t handle,
                         uint32_t size, bool isDir, uint8_t flags)
    : _fs(fs), _handle(handle), _pos(0), _size(size),
      _dirIndex(0), _flags(flags), _isDir(isDir), _valid(true) {
    strncpy(_path, path ? path : "/", sizeof(_path) - 1);
    _path[sizeof(_path) - 1] = '\0';
    if (_flags & FLAG_APPEND) {
        _pos = _size;
    }
}

NetFileImpl::~NetFileImpl() {
    close();
}

void NetFileImpl::close() {
    if (!_valid) return;
    if (!_isDir && _handle != 0 && _fs) {
        uint32_t status = 0;
        _fs->rpc(OP_CLOSE, 0, _handle, 0, 0, nullptr, 0, &status, nullptr, nullptr);
    }
    _valid = false;
    _handle = 0xFFFF;
}

const char* NetFileImpl::name() const {
    const char* slash = strrchr(_path, '/');
    return (slash && slash[1] != '\0') ? (slash + 1) : _path;
}

size_t NetFileImpl::read(uint8_t* buf, size_t size) {
    if (!_valid || _isDir || !buf || size == 0) return 0;

    size_t totalRead = 0;
    uint8_t* staging = reinterpret_cast<uint8_t*>(_fs->alignedBuffer());

    while (totalRead < size) {
        uint32_t chunk = static_cast<uint32_t>(size - totalRead);
        if (chunk > U9FS_CHUNK_SIZE) chunk = U9FS_CHUNK_SIZE;

        uint32_t status = 1, bytesRead = 0;
        if (!_fs->rpc(OP_READ, 0, _handle, _pos, chunk, nullptr, 0,
                      &status, &bytesRead, nullptr, staging, U9FS_CHUNK_SIZE)) {
            break;
        }
        if (status != 0 || bytesRead == 0) break;

        memcpy(buf + totalRead, staging, bytesRead);
        _pos += bytesRead;
        totalRead += bytesRead;
        if (bytesRead < chunk) break;
    }
    return totalRead;
}

size_t NetFileImpl::write(const uint8_t* buf, size_t size) {
    if (!_valid || _isDir || !buf || size == 0) return 0;

    size_t totalWritten = 0;
    uint8_t* staging = reinterpret_cast<uint8_t*>(_fs->alignedBuffer());

    while (totalWritten < size) {
        uint32_t chunk = static_cast<uint32_t>(size - totalWritten);
        if (chunk > U9FS_CHUNK_SIZE) chunk = U9FS_CHUNK_SIZE;

        memcpy(staging, buf + totalWritten, chunk);

        uint32_t status = 1, written = 0, newOffset = 0;
        if (!_fs->rpc(OP_WRITE, _flags, _handle, _pos, chunk, staging, chunk,
                      &status, &written, &newOffset)) {
            break;
        }
        if (status != 0 || written == 0) break;

        _pos = newOffset;
        if (_pos > _size) _size = _pos;
        totalWritten += written;
    }
    return totalWritten;
}

boolean NetFileImpl::seekDir(long position) {
    if (!_valid || !_isDir || position < 0) return false;
    _dirIndex = static_cast<uint32_t>(position);
    return true;
}

String NetFileImpl::getNextFileName(void) {
    return getNextFileName(nullptr);
}

String NetFileImpl::getNextFileName(bool* isDirOut) {
    if (!_valid || !_isDir) return String();

    char entryName[U9FS_MAX_PATH] = {0};
    uint32_t status = 1, entrySize = 0, rawExtra = 0;
    uint32_t pathLen = strlen(_path) + 1;

    if (!_fs->rpc(OP_READDIR, 0, 0, _dirIndex, pathLen, _path, pathLen,
                  &status, &entrySize, &rawExtra, entryName, sizeof(entryName))) {
        return String();
    }
    uint32_t nameLen = rawExtra & 0x7FFFFFFF;
    bool isDir = (rawExtra >> 31) != 0;
    if (status != 0 || nameLen == 0 || entryName[0] == '\0') {
        return String();
    }
    _dirIndex++;

    if (isDirOut) *isDirOut = isDir;

    char childPath[U9FS_MAX_PATH];
    size_t baseLen = strlen(_path);
    if (baseLen > 0 && _path[baseLen - 1] == '/') {
        snprintf(childPath, sizeof(childPath), "%s%s", _path, entryName);
    } else {
        snprintf(childPath, sizeof(childPath), "%s/%s", _path, entryName);
    }
    return String(childPath);
}

bool NetFileImpl::seek(uint32_t pos, SeekMode mode) {
    if (!_valid || _isDir) return false;
    int64_t target = _pos;
    if (mode == SeekSet)      target = pos;
else if (mode == SeekCur) target = static_cast<int64_t>(_pos) + static_cast<int32_t>(pos);
else if (mode == SeekEnd) target = static_cast<int64_t>(_size) + static_cast<int32_t>(pos);
if (target < 0) return false;
_pos = static_cast<uint32_t>(target);
return true;
}
fs::FileImplPtr NetFileImpl::openNextFile(const char* mode) {
if (!_valid || !_isDir) return fs::FileImplPtr();
char entryName[U9FS_MAX_PATH] = {0};
uint32_t status = 1, entrySize = 0, rawExtra = 0;
uint32_t pathLen = strlen(_path) + 1;
if (!_fs->rpc(OP_READDIR, 0, 0, _dirIndex, pathLen, _path, pathLen,
&status, &entrySize, &rawExtra, entryName, sizeof(entryName))) {
return fs::FileImplPtr();
}
uint32_t nameLen = rawExtra & 0x7FFFFFFF;
bool isDir = (rawExtra >> 31) != 0;
if (status != 0 || nameLen == 0 || entryName[0] == '\0') {
return fs::FileImplPtr();
}
_dirIndex++;
char childPath[U9FS_MAX_PATH];
size_t baseLen = strlen(_path);
if (baseLen > 0 && _path[baseLen - 1] == '/') {
snprintf(childPath, sizeof(childPath), "%s%s", _path, entryName);
} else {
snprintf(childPath, sizeof(childPath), "%s/%s", _path, entryName);
}
if (isDir) {
return fs::FileImplPtr(new NetFileImpl(_fs, childPath, 0, 0, true, FLAG_READ));
}
return _fs->open(childPath, mode ? mode : "r", false);
}
