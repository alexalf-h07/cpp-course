#include "io_util.hpp"
#include "lablog/lablog.hpp"

#include <cstdio>
#include <fstream>
#include <functional>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#endif

namespace lablog::detail {

std::vector<std::uint8_t> read_file_bytes(const std::filesystem::path &path) {
  std::ifstream in(path, std::ios::binary | std::ios::ate);
  if (!in) {
    throw io_error("failed to open file for reading: " + path.string());
  }
  const std::streamoff end_pos = in.tellg();
  if (end_pos < 0) {
    throw io_error("failed to determine file size: " + path.string());
  }
  std::vector<std::uint8_t> buf(static_cast<std::size_t>(end_pos));
  in.seekg(0, std::ios::beg);
  if (!buf.empty()) {
    in.read(reinterpret_cast<char *>(buf.data()), static_cast<std::streamsize>(buf.size()));
    if (!in || static_cast<std::size_t>(in.gcount()) != buf.size()) {
      throw io_error("short read from file: " + path.string());
    }
  }
  return buf;
}

#ifdef _WIN32

namespace {

void write_handle_all(HANDLE h, std::span<const std::uint8_t> bytes,
                      const std::filesystem::path &path,
                      const std::function<void(std::size_t, bool)> &fail_hook) {
  std::size_t total = 0;
  while (total < bytes.size()) {
    if (fail_hook) {
      fail_hook(total, false);
    }
    const DWORD chunk = static_cast<DWORD>(std::min<std::size_t>(bytes.size() - total, 64 * 1024));
    DWORD written = 0;
    if (!WriteFile(h, bytes.data() + total, chunk, &written, nullptr) || written == 0) {
      const DWORD err = GetLastError();
      throw io_error("WriteFile failed for " + path.string(), static_cast<int>(err));
    }
    total += static_cast<std::size_t>(written);
  }
  if (fail_hook) {
    fail_hook(total, true);
  }
}

} // namespace

void append_bytes(const std::filesystem::path &path, std::span<const std::uint8_t> bytes,
                  bool do_sync, const std::function<void(std::size_t, bool)> &fail_hook) {
  HANDLE h = CreateFileW(path.c_str(), FILE_APPEND_DATA | SYNCHRONIZE, FILE_SHARE_READ, nullptr,
                         OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) {
    throw io_error("CreateFileW(append) failed for " + path.string(),
                   static_cast<int>(GetLastError()));
  }

  try {
    write_handle_all(h, bytes, path, fail_hook);
    if (do_sync) {
      if (!FlushFileBuffers(h)) {
        throw io_error("FlushFileBuffers failed for " + path.string(),
                       static_cast<int>(GetLastError()));
      }
    }
  } catch (...) {
    CloseHandle(h);
    throw;
  }
  CloseHandle(h);
}

void write_new_file_synced(const std::filesystem::path &path, std::span<const std::uint8_t> bytes,
                           const std::function<void(std::size_t, bool)> &fail_hook) {
  HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                         FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) {
    throw io_error("CreateFileW(create) failed for " + path.string(),
                   static_cast<int>(GetLastError()));
  }

  try {
    write_handle_all(h, bytes, path, fail_hook);
    if (!FlushFileBuffers(h)) {
      throw io_error("FlushFileBuffers failed for " + path.string(),
                     static_cast<int>(GetLastError()));
    }
  } catch (...) {
    CloseHandle(h);
    throw;
  }
  CloseHandle(h);
}

void truncate_file_synced(const std::filesystem::path &path, std::uint64_t new_size) {
  HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                         FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) {
    throw io_error("CreateFileW(truncate) failed for " + path.string(),
                   static_cast<int>(GetLastError()));
  }

  LARGE_INTEGER li{};
  li.QuadPart = static_cast<LONGLONG>(new_size);
  if (!SetFilePointerEx(h, li, nullptr, FILE_BEGIN) || !SetEndOfFile(h)) {
    const DWORD err = GetLastError();
    CloseHandle(h);
    throw io_error("truncate failed for " + path.string(), static_cast<int>(err));
  }
  if (!FlushFileBuffers(h)) {
    const DWORD err = GetLastError();
    CloseHandle(h);
    throw io_error("FlushFileBuffers(truncate) failed for " + path.string(), static_cast<int>(err));
  }
  CloseHandle(h);
}

void atomic_replace(const std::filesystem::path &src, const std::filesystem::path &dst) {
  if (!MoveFileExW(src.c_str(), dst.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
    throw io_error("MoveFileExW failed from " + src.string() + " to " + dst.string(),
                   static_cast<int>(GetLastError()));
  }
}

#else

namespace {

void write_fd_all(int fd, std::span<const std::uint8_t> bytes, const std::filesystem::path &path,
                  const std::function<void(std::size_t, bool)> &fail_hook) {
  std::size_t total = 0;
  while (total < bytes.size()) {
    if (fail_hook) {
      fail_hook(total, false);
    }
    const ssize_t n = ::write(fd, bytes.data() + total, bytes.size() - total);
    if (n < 0) {
      if (errno == EINTR) {
        continue;
      }
      throw io_error("write failed for " + path.string(), errno);
    }
    if (n == 0) {
      throw io_error("write returned 0 for " + path.string(), EIO);
    }
    total += static_cast<std::size_t>(n);
  }
  if (fail_hook) {
    fail_hook(total, true);
  }
}

void sync_parent_dir(const std::filesystem::path &file_path) {
  const auto parent = file_path.parent_path();
  if (parent.empty()) {
    return;
  }
  const int dfd = ::open(parent.c_str(), O_RDONLY);
  if (dfd >= 0) {
    ::fsync(dfd);
    ::close(dfd);
  }
}

} // namespace

void append_bytes(const std::filesystem::path &path, std::span<const std::uint8_t> bytes,
                  bool do_sync, const std::function<void(std::size_t, bool)> &fail_hook) {
  const int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_APPEND, 0644);
  if (fd < 0) {
    throw io_error("open(append) failed for " + path.string(), errno);
  }
  try {
    write_fd_all(fd, bytes, path, fail_hook);
    if (do_sync && ::fsync(fd) != 0) {
      throw io_error("fsync failed for " + path.string(), errno);
    }
  } catch (...) {
    ::close(fd);
    throw;
  }
  if (::close(fd) != 0) {
    throw io_error("close failed for " + path.string(), errno);
  }
}

void write_new_file_synced(const std::filesystem::path &path, std::span<const std::uint8_t> bytes,
                           const std::function<void(std::size_t, bool)> &fail_hook) {
  const int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (fd < 0) {
    throw io_error("open(create) failed for " + path.string(), errno);
  }
  try {
    write_fd_all(fd, bytes, path, fail_hook);
    if (::fsync(fd) != 0) {
      throw io_error("fsync failed for " + path.string(), errno);
    }
  } catch (...) {
    ::close(fd);
    throw;
  }
  if (::close(fd) != 0) {
    throw io_error("close failed for " + path.string(), errno);
  }
}

void truncate_file_synced(const std::filesystem::path &path, std::uint64_t new_size) {
  if (::truncate(path.c_str(), static_cast<off_t>(new_size)) != 0) {
    throw io_error("truncate failed for " + path.string(), errno);
  }
  const int fd = ::open(path.c_str(), O_WRONLY);
  if (fd >= 0) {
    ::fsync(fd);
    ::close(fd);
  }
}

void atomic_replace(const std::filesystem::path &src, const std::filesystem::path &dst) {
  if (::rename(src.c_str(), dst.c_str()) != 0) {
    throw io_error("rename failed from " + src.string() + " to " + dst.string(), errno);
  }
  sync_parent_dir(dst);
}

#endif

} // namespace lablog::detail