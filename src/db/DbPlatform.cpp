#include "DbPlatform.h"

#include <QDir>
#include <QThread>

#ifdef Q_OS_UNIX
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <unistd.h>
#endif

#ifdef Q_OS_WIN
#include <windows.h>

#include <fcntl.h>
#include <io.h>
#endif

namespace obc::db::platform {

#ifdef Q_OS_WIN

namespace {

// A scanner or indexer that opened the new file goes away within a moment.
template<typename Op>
bool retried(Op op)
{
    for (int i = 0;; ++i) {
        if (op())
            return true;
        const DWORD e = GetLastError();
        if (i >= 40 || (e != ERROR_SHARING_VIOLATION && e != ERROR_ACCESS_DENIED && e != ERROR_LOCK_VIOLATION
                        && e != ERROR_DIR_NOT_EMPTY))
            return false;
        QThread::msleep(i < 10 ? 10 : 50);
    }
}

std::wstring native(const QString &path)
{
    return QDir::toNativeSeparators(path).toStdWString();
}

} // namespace

bool syncFile(QFile &f)
{
    if (!f.flush())
        return false;
    const auto h = reinterpret_cast<HANDLE>(_get_osfhandle(f.handle()));
    return h != INVALID_HANDLE_VALUE && FlushFileBuffers(h);
}

void syncPath(const QString &path, bool isDirectory)
{
    if (isDirectory)
        return; // NTFS journals its metadata; platform::rename writes through
    const HANDLE h = CreateFileW(native(path).c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                 nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
        FlushFileBuffers(h);
        CloseHandle(h);
    }
}

bool hardLink(const QString &from, const QString &to)
{
    return CreateHardLinkW(native(to).c_str(), native(from).c_str(), nullptr);
}

bool rename(const QString &from, const QString &to, bool replace)
{
    const std::wstring f = native(from), t = native(to);
    const DWORD flags = MOVEFILE_WRITE_THROUGH | (replace ? MOVEFILE_REPLACE_EXISTING : 0);
    return retried([&] { return MoveFileExW(f.c_str(), t.c_str(), flags) != 0; });
}

bool remove(const QString &path)
{
    const std::wstring p = native(path);
    return retried([&] {
        if (DeleteFileW(p.c_str()))
            return true;
        const DWORD e = GetLastError();
        if (e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND)
            return true;
        SetLastError(e);
        return false;
    });
}

bool openShared(QFile &f)
{
    const HANDLE h = CreateFileW(native(f.fileName()).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                 OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE)
        return false;
    const int fd = _open_osfhandle(reinterpret_cast<intptr_t>(h), _O_RDONLY | _O_BINARY);
    if (fd < 0) {
        CloseHandle(h);
        return false;
    }
    if (!f.open(fd, QIODevice::ReadOnly, QFileDevice::AutoCloseHandle)) {
        _close(fd);
        return false;
    }
    return true;
}

bool processAlive(qint64 pid)
{
    if (pid <= 0)
        return false;
    const HANDLE h = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, DWORD(pid));
    if (!h)
        return GetLastError() == ERROR_ACCESS_DENIED; // another user's process
    const bool alive = WaitForSingleObject(h, 0) == WAIT_TIMEOUT;
    CloseHandle(h);
    return alive;
}

#else

bool syncFile(QFile &f)
{
    if (!f.flush())
        return false;
    return ::fsync(f.handle()) == 0;
}

void syncPath(const QString &path, bool isDirectory)
{
    const int fd = ::open(QFile::encodeName(path).constData(), isDirectory ? O_RDONLY | O_DIRECTORY : O_RDONLY);
    if (fd >= 0) {
        ::fsync(fd);
        ::close(fd);
    }
}

bool hardLink(const QString &from, const QString &to)
{
    return ::link(QFile::encodeName(from).constData(), QFile::encodeName(to).constData()) == 0;
}

bool rename(const QString &from, const QString &to, bool replace)
{
    if (replace)
        QFile::remove(to);
    return QDir().rename(from, to);
}

bool remove(const QString &path)
{
    return QFile::remove(path) || !QFile::exists(path);
}

bool openShared(QFile &f)
{
    return f.open(QIODevice::ReadOnly);
}

bool processAlive(qint64 pid)
{
    return pid > 0 && (::kill(pid_t(pid), 0) == 0 || errno == EPERM);
}

#endif

} // namespace obc::db::platform
