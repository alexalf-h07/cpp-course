#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <iterator>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace lablog {

// Вариант v = 1: K = 0 (метка — строка, отсчёт — строка)
using label_t = std::string;
using value_t = std::string;

// Иерархия исключений (§3.1, C8)
class error : public std::runtime_error {
public:
  using std::runtime_error::runtime_error;
};

class io_error : public error {
public:
  io_error(const std::string &msg, int err_code = 0)
      : error(msg), code_(err_code) {}

  int code() const noexcept { return code_; }

private:
  int code_ = 0;
};

class corrupt_error : public error {
public:
  corrupt_error(const std::string &msg, std::uint64_t offset = 0)
      : error(msg), offset_(offset) {}

  std::uint64_t offset() const noexcept { return offset_; }

private:
  std::uint64_t offset_ = 0;
};

class unknown_version : public corrupt_error {
public:
  unknown_version(const std::string &msg, std::uint32_t version,
                  std::uint64_t offset = 4)
      : corrupt_error(msg, offset), version_(version) {}

  std::uint32_t version() const noexcept { return version_; }

private:
  std::uint32_t version_ = 0;
};

// Контрольная сумма Fletcher-32 (вариант C = 1, §4.5)
std::uint32_t fletcher32(std::span<const std::uint8_t> data) noexcept;
std::uint32_t fletcher32(const std::string &text) noexcept;

struct config {
  std::size_t ram_limit =
      1024 * 1024; // лимит ОЗУ для кэша значений (§3.5, M = 1 FIFO)
  std::size_t compact_ops_threshold =
      128; // триггер автоуплотнения (вариант T = 1)

  // Тестовый хук инъекции отказа (§6.3):
  // если задан, вызывается при записи в журнал/сводку перед/после записи байтов
  // и перед fsync. Возврат false или выброс io_error симулирует отказ питания.
  std::function<void(std::size_t bytes_written, bool before_fsync)> fail_hook =
      nullptr;
};

class logger {
public:
  explicit logger(std::filesystem::path dir, config cfg = {});
  ~logger();

  logger(const logger &) = delete;
  logger &operator=(const logger &) = delete;
  logger(logger &&) noexcept;
  logger &operator=(logger &&) noexcept;

  std::optional<value_t> record(label_t label, value_t value);
  std::optional<value_t> read(const label_t &label) const;
  std::optional<value_t> erase(const label_t &label);

  std::size_t size() const noexcept;
  std::size_t journal_size() const noexcept;
  std::size_t
  cached_entries() const noexcept; // наблюдаемость для тестов вытеснения FIFO

  // Итератор с фиксированным снимком ключей на момент создания и чтением
  // актуального значения (C5, C6)
  class iterator {
  public:
    using iterator_category = std::input_iterator_tag;
    using value_type = std::pair<label_t, value_t>;
    using difference_type = std::ptrdiff_t;

    iterator() = default;
    value_type operator*() const;
    iterator &operator++();
    iterator operator++(int);
    bool operator==(const iterator &other) const noexcept;
    bool operator!=(const iterator &other) const noexcept {
      return !(*this == other);
    }

  private:
    friend class logger;
    iterator(const logger *owner,
             std::shared_ptr<const std::vector<label_t>> keys, std::size_t idx);
    void skip_erased();

    const logger *owner_ = nullptr;
    std::shared_ptr<const std::vector<label_t>> keys_;
    std::size_t idx_ = 0;
  };

  struct range_view {
    iterator b;
    iterator e;
    iterator begin() const { return b; }
    iterator end() const { return e; }
  };

  iterator begin() const;
  iterator end() const;

  // Вариант S = 0: диапазонный просмотр по префиксу строки
  range_view prefix_range(const std::string &prefix) const;

  void summary();
  void compact();

private:
  struct impl;
  std::unique_ptr<impl> impl_;
};

} // namespace lablog
