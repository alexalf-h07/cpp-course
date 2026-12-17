#pragma once

#include <cstddef>
#include <cstdint>
#include <iosfwd>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

namespace jilog {

struct position {
  std::size_t line = 1;
  std::size_t column = 1;
};

class error : public std::runtime_error {
public:
  explicit error(const std::string &msg, std::optional<position> pos = std::nullopt)
      : std::runtime_error(msg), pos_(pos) {}

  std::optional<position> pos() const noexcept {
    return pos_;
  }

private:
  std::optional<position> pos_;
};

class syntax_error : public error {
public:
  syntax_error(position pos, std::string_view reason)
      : error("ЖИ-1: строка " + std::to_string(pos.line) + ", столбец " +
                  std::to_string(pos.column) + ": " + std::string(reason),
              pos) {}
};

class type_error : public error {
public:
  explicit type_error(const std::string &msg) : error(msg) {}
};

struct parse_options {
  std::size_t max_depth = 128;
};

struct write_options {
  bool pretty = false;
  std::size_t indent_size = 2;
};

class node {
public:
  enum class kind { blank, flag, number, text, list, table };

  using list_type = std::vector<node>;

  struct table_type {
    std::vector<std::pair<std::string, node>> entries;
    std::unordered_map<std::string, std::size_t> index;

    bool operator==(const table_type &other) const;
  };

  node() noexcept : value_(std::monostate{}) {}
  node(std::nullptr_t) noexcept : value_(std::monostate{}) {}
  node(bool b) noexcept : value_(b) {}
  node(double num) noexcept : value_(num) {}
  node(int num) noexcept : value_(static_cast<double>(num)) {}
  node(std::int64_t num) noexcept : value_(static_cast<double>(num)) {}
  node(std::string s) noexcept : value_(std::move(s)) {}
  node(const char *s) : value_(std::string(s)) {}
  node(std::string_view sv) : value_(std::string(sv)) {}

  node(const node &other);
  node &operator=(const node &other);
  node(node &&other) noexcept;
  node &operator=(node &&other) noexcept;
  ~node() = default;

  static node make_list(list_type items = {});
  static node make_table();

  kind get_kind() const noexcept;

  bool is_blank() const noexcept {
    return get_kind() == kind::blank;
  }
  bool is_flag() const noexcept {
    return get_kind() == kind::flag;
  }
  bool is_number() const noexcept {
    return get_kind() == kind::number;
  }
  bool is_text() const noexcept {
    return get_kind() == kind::text;
  }
  bool is_list() const noexcept {
    return get_kind() == kind::list;
  }
  bool is_table() const noexcept {
    return get_kind() == kind::table;
  }

  bool as_flag() const;
  double as_number() const;
  const std::string &as_text() const;

  std::size_t size() const;

  void push_back(node item);
  const node &operator[](std::size_t idx) const;
  node &operator[](std::size_t idx);

  bool contains(const std::string &key) const;
  void set(std::string key, node val);
  bool insert_if_absent(std::string key, node val);
  const node &operator[](const std::string &key) const;
  node &operator[](const std::string &key);
  const std::vector<std::pair<std::string, node>> &entries() const;

  bool operator==(const node &other) const;
  bool operator!=(const node &other) const {
    return !(*this == other);
  }

private:
  using list_ptr = std::unique_ptr<list_type>;
  using table_ptr = std::unique_ptr<table_type>;
  using storage_t = std::variant<std::monostate, bool, double, std::string, list_ptr, table_ptr>;

  storage_t value_;
};

node parse(std::string_view input, parse_options opts = {});
node parse(std::istream &in, parse_options opts = {});

std::string to_string(const node &root, write_options opts = {});
void write(std::ostream &out, const node &root, write_options opts = {});

} // namespace jilog