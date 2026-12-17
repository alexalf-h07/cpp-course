#include "jilog/jilog.hpp"
#include <cmath>

#include <bit>

namespace jilog {

bool node::table_type::operator==(const table_type &other) const {
  return entries == other.entries;
}

node::node(const node &other) {
  switch (other.get_kind()) {
  case kind::blank:
    value_ = std::monostate{};
    break;
  case kind::flag:
    value_ = std::get<bool>(other.value_);
    break;
  case kind::number:
    value_ = std::get<double>(other.value_);
    break;
  case kind::text:
    value_ = std::get<std::string>(other.value_);
    break;
  case kind::list: {
    const auto &src = *std::get<list_ptr>(other.value_);
    value_ = std::make_unique<list_type>(src);
    break;
  }
  case kind::table: {
    const auto &src = *std::get<table_ptr>(other.value_);
    auto copy = std::make_unique<table_type>();
    copy->entries = src.entries;
    copy->index = src.index;
    value_ = std::move(copy);
    break;
  }
  }
}

node &node::operator=(const node &other) {
  if (this != &other) {
    node tmp(other);
    *this = std::move(tmp);
  }
  return *this;
}

node::node(node &&other) noexcept : value_(std::move(other.value_)) {
  other.value_ = std::monostate{};
}

node &node::operator=(node &&other) noexcept {
  if (this != &other) {
    value_ = std::move(other.value_);
    other.value_ = std::monostate{};
  }
  return *this;
}

node node::make_list(list_type items) {
  node n;
  n.value_ = std::make_unique<list_type>(std::move(items));
  return n;
}

node node::make_table() {
  node n;
  n.value_ = std::make_unique<table_type>();
  return n;
}

node::kind node::get_kind() const noexcept {
  switch (value_.index()) {
  case 0:
    return kind::blank;
  case 1:
    return kind::flag;
  case 2:
    return kind::number;
  case 3:
    return kind::text;
  case 4:
    return kind::list;
  case 5:
    return kind::table;
  default:
    return kind::blank;
  }
}

bool node::as_flag() const {
  if (const auto *p = std::get_if<bool>(&value_)) {
    return *p;
  }
  throw type_error("узел не является флагом");
}

double node::as_number() const {
  if (const auto *p = std::get_if<double>(&value_)) {
    return *p;
  }
  throw type_error("узел не является числом");
}

const std::string &node::as_text() const {
  if (const auto *p = std::get_if<std::string>(&value_)) {
    return *p;
  }
  throw type_error("узел не является строкой");
}

std::size_t node::size() const {
  if (const auto *p = std::get_if<list_ptr>(&value_)) {
    return (*p)->size();
  }
  if (const auto *p = std::get_if<table_ptr>(&value_)) {
    return (*p)->entries.size();
  }
  throw type_error("размер определён только для списка и таблицы");
}

void node::push_back(node item) {
  auto *p = std::get_if<list_ptr>(&value_);
  if (!p) {
    throw type_error("push_back применим только к списку");
  }
  (*p)->push_back(std::move(item));
}

const node &node::operator[](std::size_t idx) const {
  const auto *p = std::get_if<list_ptr>(&value_);
  if (!p) {
    throw type_error("индексация по номеру применима только к списку");
  }
  if (idx >= (*p)->size()) {
    throw type_error("индекс списка вне диапазона");
  }
  return (**p)[idx];
}

node &node::operator[](std::size_t idx) {
  auto *p = std::get_if<list_ptr>(&value_);
  if (!p) {
    throw type_error("индексация по номеру применима только к списку");
  }
  if (idx >= (*p)->size()) {
    throw type_error("индекс списка вне диапазона");
  }
  return (**p)[idx];
}

bool node::contains(const std::string &key) const {
  const auto *p = std::get_if<table_ptr>(&value_);
  if (!p) {
    throw type_error("contains применим только к таблице");
  }
  return (*p)->index.find(key) != (*p)->index.end();
}

void node::set(std::string key, node val) {
  auto *p = std::get_if<table_ptr>(&value_);
  if (!p) {
    throw type_error("set применим только к таблице");
  }
  auto it = (*p)->index.find(key);
  if (it != (*p)->index.end()) {
    (*p)->entries[it->second].second = std::move(val);
  } else {
    std::size_t pos = (*p)->entries.size();
    (*p)->entries.emplace_back(key, std::move(val));
    (*p)->index.emplace(std::move(key), pos);
  }
}

bool node::insert_if_absent(std::string key, node val) {
  auto *p = std::get_if<table_ptr>(&value_);
  if (!p) {
    throw type_error("insert_if_absent применим только к таблице");
  }
  if ((*p)->index.find(key) != (*p)->index.end()) {
    return false;
  }
  std::size_t pos = (*p)->entries.size();
  (*p)->entries.emplace_back(key, std::move(val));
  (*p)->index.emplace(std::move(key), pos);
  return true;
}

const node &node::operator[](const std::string &key) const {
  const auto *p = std::get_if<table_ptr>(&value_);
  if (!p) {
    throw type_error("индексация по ключу применима только к таблице");
  }
  auto it = (*p)->index.find(key);
  if (it == (*p)->index.end()) {
    throw type_error("ключ не найден в таблице: " + key);
  }
  return (*p)->entries[it->second].second;
}

node &node::operator[](const std::string &key) {
  auto *p = std::get_if<table_ptr>(&value_);
  if (!p) {
    throw type_error("индексация по ключу применима только к таблице");
  }
  auto it = (*p)->index.find(key);
  if (it == (*p)->index.end()) {
    throw type_error("ключ не найден в таблице: " + key);
  }
  return (*p)->entries[it->second].second;
}

const std::vector<std::pair<std::string, node>> &node::entries() const {
  const auto *p = std::get_if<table_ptr>(&value_);
  if (!p) {
    throw type_error("entries применим только к таблице");
  }
  return (*p)->entries;
}

bool node::operator==(const node &other) const {
  if (get_kind() != other.get_kind()) {
    return false;
  }
  switch (get_kind()) {
  case kind::blank:
    return true;
  case kind::flag:
    return std::get<bool>(value_) == std::get<bool>(other.value_);
  case kind::number: {
    double a = std::get<double>(value_);
    double b = std::get<double>(other.value_);
    if (a == 0.0 && b == 0.0) {
      return std::signbit(a) == std::signbit(b);
    }
    return a == b;
  }
  case kind::text:
    return std::get<std::string>(value_) == std::get<std::string>(other.value_);
  case kind::list:
    return *std::get<list_ptr>(value_) == *std::get<list_ptr>(other.value_);
  case kind::table:
    return *std::get<table_ptr>(value_) == *std::get<table_ptr>(other.value_);
  }
  return false;
}

} // namespace jilog
