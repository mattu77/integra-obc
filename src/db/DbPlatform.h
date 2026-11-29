// The file-system and process primitives of the OBC Database that differ
// between platforms (specs/db/storage.md ST§4, daemon.md D§7.3). On Unix they
// are plain fsync / link / rename. On Windows an open file cannot be renamed
// or deleted unless every handle was opened with FILE_SHARE_DELETE, a virus
// scanner or the indexer can hold any new file for a moment, and durability
// comes from FlushFileBuffers plus MoveFileEx(MOVEFILE_WRITE_THROUGH) (NTFS
// journals directories itself, there is no directory fsync).
#pragma once

#include <QFile>
#include <QString>

namespace obc::db::platform {

// Flushes `f` to the device (fsync, FlushFileBuffers).
bool syncFile(QFile &f);
// fsync of a path that is not open; a directory is a no-op on Windows.
void syncPath(const QString &path, bool isDirectory);

// A hard link at `to`; false when the volume cannot (the caller copies).
bool hardLink(const QString &from, const QString &to);

// Renames a file or directory; `replace` overwrites a target file. Durable
// (write-through) on Windows and retried while another process briefly holds
// the file. Without `replace` the target must not exist.
bool rename(const QString &from, const QString &to, bool replace = false);

// QFile::remove, retried on Windows for the same reason. False when the file
// is still there afterwards; a missing file counts as removed.
bool remove(const QString &path);

// Opens for reading so that the open file can still be renamed, deleted and
// hard-linked by others, as on Unix (FILE_SHARE_DELETE on Windows).
bool openShared(QFile &f);

// The process exists (it may belong to another user).
bool processAlive(qint64 pid);

} // namespace obc::db::platform
