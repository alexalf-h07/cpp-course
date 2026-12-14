#include "jilog/jilog.hpp"

#include <charconv>
#include <cmath>
#include <cstdio>
#include <ostream>
#include <sstream>

namespace jilog {
namespace {

bool is_valid_unquoted_key(std::string_view key) noexcept {
  if (key.empty()) {
    return false;
  }
  unsigned char first = static_cast<unsigned char>(key[0]);
  if (!((first >= 'A' && first <= 'Z') || (first >= 'a' && first <= 'z') || first == '_')) {
    return false;
  }
  for (std::size_t i = 1; i < key.size(); ++i) {
    unsigned char c = static_cast<unsigned char>(key[i]);
    if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) {
      return false;
    }
  }
  return true;
}

void write_escaped_string(std::ostream &out, std::string_view s) {
  out.put('"');
  for (unsigned char c : s) {
    switch (c) {
    case '"':
      out.write("\\\"", 2);
      break;
    case '\\':
      out.write("\\\\", 2);
      break;
    case '\b':
      out.write("\\b", 2);
      break;
    case '\f':
      out.write("\\f", 2);
      break;
    case '\n':
      out.write("\\n", 2);
      break;
    case '\r':
      out.write("\\r", 2);
      break;
    case '\t':
      out.write("\\t", 2);
      break;
    default:
      if (c < 0x20) {
        char buf[7];
        std::snprintf(buf, sizeof(buf), "\\u%04X", static_cast<unsigned int>(c));
        out.write(buf, 6);
      } else {
        // Вариант v=1 (D=0): не-ASCII (> U+007F) выводятся как есть в UTF-8
        out.put(static_cast<char>(c));
      }
      break;
    }
  }
  out.put('"');
}

void write_number(std::ostream &out, double num) {
  if (!std::isfinite(num)) {
    throw error("недопустимое нечисловое значение NaN/Infinity при сериализации");
  }
  if (num == 0.0) {
    if (std::signbit(num)) {
      out.write("-0", 2);
    } else {
      out.put('0');
    }
    return;
  }
  char buf[64];
  auto [ptr, ec] = std::to_chars(buf, buf + sizeof(buf), num);
  if (ec != std::errc{}) {
    throw error("ошибка форматирования числа");
  }
  out.write(buf, ptr - buf);
}

void write_indent(std::ostream &out, std::size_t level, std::size_t indent_size) {
  std::size_t spaces = level * indent_size;
  for (std::size_t i = 0; i < spaces; ++i) {
    out.put(' ');
  }
}

void write_node(std::ostream &out, const node &n, const write_options &opts, std::size_t level) {
  switch (n.get_kind()) {
  case node::kind::blank:
    out.write("null", 4);
    break;
  case node::kind::flag:
    if (n.as_flag()) {
      out.write("true", 4);
    } else {
      out.write("false", 5);
    }
    break;
  case node::kind::number:
    write_number(out, n.as_number());
    break;
  case node::kind::text:
    write_escaped_string(out, n.as_text());
    break;
  case node::kind::list: {
    std::size_t count = n.size();
    if (count == 0) {
      out.write("[]", 2);
      break;
    }
    out.put('[');
    for (std::size_t i = 0; i < count; ++i) {
      if (i > 0) {
        out.put(',');
      }
      if (opts.pretty) {
        out.put('\n');
        write_indent(out, level + 1, opts.indent_size);
      }
      write_node(out, n[i], opts, level + 1);
    }
    if (opts.pretty) {
      out.put('\n');
      write_indent(out, level, opts.indent_size);
    }
    out.put(']');
    break;
  }
  case node::kind::table: {
    const auto &items = n.entries();
    if (items.empty()) {
      out.write("{}", 2);
      break;
    }
    out.put('{');
    for (std::size_t i = 0; i < items.size(); ++i) {
      const auto &[key, val] = items[i];
      if (!is_valid_unquoted_key(key)) {
        throw error("ключ '" + key + "' не соответствует синтаксису ЖИ-1 [A-Za-z_][A-Za-z0-9_]*");
      }
      if (i > 0) {
        out.put(',');
      }
      if (opts.pretty) {
        out.put('\n');
        write_indent(out, level + 1, opts.indent_size);
      }
      out.write(key.data(), static_cast<std::streamsize>(key.size()));
      out.put(':');
      if (opts.pretty) {
        out.put(' ');
      }
      write_node(out, val, opts, level + 1);
    }
    if (opts.pretty) {
      out.put('\n');
      write_indent(out, level, opts.indent_size);
    }
    out.put('}');
    break;
  }
  }
}

} // namespace

void write(std::ostream &out, const node &root, write_options opts) {
  write_node(out, root, opts, 0);
  if (out.fail()) {
    throw error("ошибка записи в выходной поток");
  }
}

std::string to_string(const node &root, write_options opts) {
  std::ostringstream oss;
  write(oss, root, opts);
  return oss.str();
}

} // namespace jilog