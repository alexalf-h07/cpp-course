#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <span>
#include <vector>

namespace lablog::detail {

// Читает весь файл в память; бросает io_error при ошибке открытия/чтения.
std::vector<std::uint8_t> read_file_bytes(const std::filesystem::path &path);

// Дописывает буфер в конец файла (создавая его при необходимости),
// вызывая fail_hook (если задан) и fsync (FlushFileBuffers / fsync) при do_sync == true.
void append_bytes(const std::filesystem::path &path, std::span<const std::uint8_t> bytes,
                  bool do_sync, const std::function<void(std::size_t, bool)> &fail_hook = nullptr);

// Перезаписывает новый файл целиком и выполняет fsync.
void write_new_file_synced(const std::filesystem::path &path, std::span<const std::uint8_t> bytes,
                           const std::function<void(std::size_t, bool)> &fail_hook = nullptr);

// Усекает существующий файл до указанного размера и выполняет fsync.
void truncate_file_synced(const std::filesystem::path &path, std::uint64_t new_size);

// Атомарно заменяет dst файлом src (MoveFileExW на Windows / rename на POSIX) + sync каталога.
void atomic_replace(const std::filesystem::path &src, const std::filesystem::path &dst);

} // namespace lablog::detail