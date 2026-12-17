#include "jilog/jilog.hpp"

#include <cctype>
#include <charconv>
#include <cmath>
#include <cstring>
#include <istream>
#include <limits>
#include <sstream>

namespace jilog {
namespace {

constexpr std::uint64_t kMaxSafeInt = 9007199254740992ULL; // 2^53

bool is_ascii_alpha(unsigned char c) noexcept {
  return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}

bool is_ascii_digit(unsigned char c) noexcept {
  return c >= '0' && c <= '9';
}

bool is_hex_digit(unsigned char c) noexcept {
  return is_ascii_digit(c) || (c >= 'A' && c <= 'F') || (c >= 'a' && c <= 'f');
}

unsigned int hex_value(unsigned char c) noexcept {
  if (c >= '0' && c <= '9') {
    return static_cast<unsigned int>(c - '0');
  }
  if (c >= 'A' && c <= 'F') {
    return static_cast<unsigned int>(c - 'A' + 10);
  }
  return static_cast<unsigned int>(c - 'a' + 10);
}

bool is_key_start(unsigned char c) noexcept {
  return is_ascii_alpha(c) || c == '_';
}

bool is_key_continue(unsigned char c) noexcept {
  return is_key_start(c) || is_ascii_digit(c);
}

void append_utf8(std::string &out, std::uint32_t cp) {
  if (cp <= 0x7F) {
    out.push_back(static_cast<char>(cp));
  } else if (cp <= 0x7FF) {
    out.push_back(static_cast<char>(0xC0 | ((cp >> 6) & 0x1F)));
    out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
  } else if (cp <= 0xFFFF) {
    out.push_back(static_cast<char>(0xE0 | ((cp >> 12) & 0x0F)));
    out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
  } else {
    out.push_back(static_cast<char>(0xF0 | ((cp >> 18) & 0x07)));
    out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
  }
}

class parser {
public:
  parser(std::string_view input, parse_options opts) : src_(input), opts_(opts) {}

  node parse_document() {
    skip_bom_if_present();
    skip_ws();
    if (eof()) {
      throw syntax_error(pos_, "пустой ввод");
    }
    node result = parse_value(0);
    skip_ws();
    if (!eof()) {
      throw syntax_error(pos_, "лишние данные после корневого значения");
    }
    return result;
  }

private:
  std::string_view src_;
  parse_options opts_;
  std::size_t idx_ = 0;
  position pos_{1, 1};

  bool eof() const noexcept {
    return idx_ >= src_.size();
  }

  char peek() const noexcept {
    return src_[idx_];
  }

  char get() noexcept {
    char c = src_[idx_++];
    if (c == '\n') {
      pos_.line += 1;
      pos_.column = 1;
    } else {
      pos_.column += 1;
    }
    return c;
  }

  void skip_bom_if_present() {
    if (src_.size() >= 3 && static_cast<unsigned char>(src_[0]) == 0xEF &&
        static_cast<unsigned char>(src_[1]) == 0xBB &&
        static_cast<unsigned char>(src_[2]) == 0xBF) {
      idx_ = 3;
      pos_ = {1, 1};
    }
  }

  void skip_ws() {
    while (!eof()) {
      char c = peek();
      if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
        get();
      } else {
        break;
      }
    }
  }

  node parse_value(std::size_t depth) {
    skip_ws();
    if (eof()) {
      throw syntax_error(pos_, "неожиданный конец ввода при чтении значения");
    }
    char c = peek();
    if (c == '{') {
      return parse_table(depth + 1);
    }
    if (c == '[') {
      return parse_list(depth + 1);
    }
    if (c == '"') {
      return parse_string();
    }
    if (c == '-' || is_ascii_digit(static_cast<unsigned char>(c))) {
      return parse_number();
    }
    if (c == 't' || c == 'f' || c == 'n') {
      return parse_keyword();
    }
    throw syntax_error(pos_, std::string("недопустимый символ '") + c + "'");
  }

  node parse_keyword() {
    position start = pos_;
    std::size_t begin = idx_;
    while (!eof() && is_ascii_alpha(static_cast<unsigned char>(peek()))) {
      get();
    }
    std::string_view word = src_.substr(begin, idx_ - begin);
    if (word == "true") {
      return node(true);
    }
    if (word == "false") {
      return node(false);
    }
    if (word == "null") {
      return node(nullptr);
    }
    throw syntax_error(start, "неизвестное ключевое слово '" + std::string(word) + "'");
  }

  std::uint16_t parse_hex4(position esc_pos) {
    std::uint16_t code = 0;
    for (int i = 0; i < 4; ++i) {
      if (eof()) {
        throw syntax_error(esc_pos, "неполная escape-последовательность \\uXXXX");
      }
      unsigned char c = static_cast<unsigned char>(peek());
      if (!is_hex_digit(c)) {
        throw syntax_error(pos_, "недопустимый шестнадцатеричный символ в \\uXXXX");
      }
      get();
      code = static_cast<std::uint16_t>((code << 4) | hex_value(c));
    }
    return code;
  }

  node parse_string() {
    position open_pos = pos_;
    get(); // '"'
    std::string out;
    while (!eof()) {
      unsigned char uc = static_cast<unsigned char>(peek());
      if (uc == '"') {
        get();
        return node(std::move(out));
      }
      if (uc < 0x20) {
        throw syntax_error(pos_, "неэкранированный управляющий символ в строке");
      }
      if (uc == '\\') {
        position esc_pos = pos_;
        get(); // '\\'
        if (eof()) {
          throw syntax_error(esc_pos, "незавершённая escape-последовательность");
        }
        char esc = get();
        switch (esc) {
        case '"':
          out.push_back('"');
          break;
        case '\\':
          out.push_back('\\');
          break;
        case '/':
          out.push_back('/');
          break;
        case 'b':
          out.push_back('\b');
          break;
        case 'f':
          out.push_back('\f');
          break;
        case 'n':
          out.push_back('\n');
          break;
        case 'r':
          out.push_back('\r');
          break;
        case 't':
          out.push_back('\t');
          break;
        case 'u': {
          std::uint16_t high = parse_hex4(esc_pos);
          if (high >= 0xD800 && high <= 0xDBFF) {
            if (idx_ + 2 > src_.size() || src_[idx_] != '\\' || src_[idx_ + 1] != 'u') {
              throw syntax_error(esc_pos, "ожидалась младшая суррогатная пара \\uXXXX");
            }
            position low_pos = pos_;
            get(); // '\\'
            get(); // 'u'
            std::uint16_t low = parse_hex4(low_pos);
            if (low < 0xDC00 || low > 0xDFFF) {
              throw syntax_error(low_pos, "некорректный младший суррогат UTF-16");
            }
            std::uint32_t cp = 0x10000U + ((static_cast<std::uint32_t>(high - 0xD800U) << 10) |
                                           static_cast<std::uint32_t>(low - 0xDC00U));
            append_utf8(out, cp);
          } else if (high >= 0xDC00 && high <= 0xDFFF) {
            throw syntax_error(esc_pos, "изолированный младший суррогат UTF-16");
          } else {
            append_utf8(out, high);
          }
          break;
        }
        default:
          throw syntax_error(esc_pos, std::string("недопустимый escape '\\") + esc + "'");
        }
      } else {
        // Проверка корректности UTF-8 последовательности
        if (uc <= 0x7F) {
          out.push_back(get());
        } else {
          position utf_pos = pos_;
          std::size_t expected_len = 0;
          std::uint32_t cp = 0;
          std::uint32_t min_cp = 0;
          if ((uc & 0xE0) == 0xC0) {
            expected_len = 2;
            cp = uc & 0x1F;
            min_cp = 0x80;
          } else if ((uc & 0xF0) == 0xE0) {
            expected_len = 3;
            cp = uc & 0x0F;
            min_cp = 0x800;
          } else if ((uc & 0xF8) == 0xF0) {
            expected_len = 4;
            cp = uc & 0x07;
            min_cp = 0x10000;
          } else {
            throw syntax_error(utf_pos, "некорректный стартовый байт UTF-8");
          }
          if (idx_ + expected_len > src_.size()) {
            throw syntax_error(utf_pos, "обрезанная последовательность UTF-8");
          }
          out.push_back(get());
          for (std::size_t i = 1; i < expected_len; ++i) {
            unsigned char cont = static_cast<unsigned char>(peek());
            if ((cont & 0xC0) != 0x80) {
              throw syntax_error(utf_pos, "некорректный байт продолжения UTF-8");
            }
            cp = (cp << 6) | (cont & 0x3F);
            out.push_back(get());
          }
          if (cp < min_cp || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) {
            throw syntax_error(utf_pos, "недопустимая кодовая точка UTF-8");
          }
        }
      }
    }
    throw syntax_error(open_pos, "незакрытая строковая константа");
  }

  node parse_number() {
    position start_pos = pos_;
    std::size_t begin = idx_;
    bool negative = false;
    if (peek() == '-') {
      negative = true;
      get();
    }
    if (eof() || !is_ascii_digit(static_cast<unsigned char>(peek()))) {
      throw syntax_error(start_pos, "ожидалась цифра после '-'");
    }

    std::size_t int_begin = idx_;
    if (peek() == '0') {
      get();
      if (!eof() && is_ascii_digit(static_cast<unsigned char>(peek()))) {
        throw syntax_error(start_pos, "ведущие нули в числе запрещены");
      }
    } else {
      while (!eof() && is_ascii_digit(static_cast<unsigned char>(peek()))) {
        get();
      }
    }
    std::size_t int_end = idx_;

    bool has_frac = false;
    if (!eof() && peek() == '.') {
      has_frac = true;
      get();
      if (eof() || !is_ascii_digit(static_cast<unsigned char>(peek()))) {
        throw syntax_error(pos_, "ожидалась цифра после десятичной точки");
      }
      while (!eof() && is_ascii_digit(static_cast<unsigned char>(peek()))) {
        get();
      }
    }

    bool has_exp = false;
    if (!eof() && (peek() == 'e' || peek() == 'E')) {
      has_exp = true;
      get();
      if (!eof() && (peek() == '+' || peek() == '-')) {
        get();
      }
      if (eof() || !is_ascii_digit(static_cast<unsigned char>(peek()))) {
        throw syntax_error(pos_, "ожидалась цифра в показателе степени");
      }
      while (!eof() && is_ascii_digit(static_cast<unsigned char>(peek()))) {
        get();
      }
    }

    // Вариант v=1 (A=1): целое без дробной части и экспоненты проверяем на |x| < 2^53
    if (!has_frac && !has_exp) {
      std::string_view int_str = src_.substr(int_begin, int_end - int_begin);
      std::uint64_t mag = 0;
      auto [ptr, ec] = std::from_chars(int_str.data(), int_str.data() + int_str.size(), mag);
      if (ec != std::errc{} || mag >= kMaxSafeInt) {
        throw syntax_error(start_pos, "целое число выходит за пределы |x| < 2^53");
      }
      double val = static_cast<double>(mag);
      if (negative) {
        val = (mag == 0) ? -0.0 : -val;
      }
      return node(val);
    }

    std::string_view num_str = src_.substr(begin, idx_ - begin);
    double val = 0.0;
    auto [ptr, ec] = std::from_chars(num_str.data(), num_str.data() + num_str.size(), val);
    if (ec != std::errc{} || !std::isfinite(val)) {
      throw syntax_error(start_pos, "число вне представимого диапазона double");
    }
    return node(val);
  }

  node parse_list(std::size_t depth) {
    if (depth > opts_.max_depth) {
      throw syntax_error(pos_, "превышена максимальная глубина вложенности");
    }
    position open_pos = pos_;
    get(); // '['
    node list = node::make_list();
    skip_ws();
    if (!eof() && peek() == ']') {
      get();
      return list;
    }
    while (true) {
      list.push_back(parse_value(depth));
      skip_ws();
      if (eof()) {
        throw syntax_error(open_pos, "незакрытый список '['");
      }
      char c = peek();
      if (c == ']') {
        get();
        return list;
      }
      if (c == ',') {
        position comma_pos = pos_;
        get();
        skip_ws();
        if (!eof() && peek() == ']') {
          throw syntax_error(comma_pos, "висячая запятая в списке запрещена");
        }
        continue;
      }
      throw syntax_error(pos_, "ожидалась ',' или ']' в списке");
    }
  }

  std::string parse_unquoted_key() {
    position key_pos = pos_;
    if (eof() || !is_key_start(static_cast<unsigned char>(peek()))) {
      if (!eof() && peek() == '"') {
        throw syntax_error(key_pos, "ключи в кавычках запрещены; ожидался идентификатор");
      }
      throw syntax_error(key_pos, "ожидался идентификатор ключа [A-Za-z_][A-Za-z0-9_]*");
    }
    std::size_t begin = idx_;
    while (!eof() && is_key_continue(static_cast<unsigned char>(peek()))) {
      get();
    }
    return std::string(src_.substr(begin, idx_ - begin));
  }

  node parse_table(std::size_t depth) {
    if (depth > opts_.max_depth) {
      throw syntax_error(pos_, "превышена максимальная глубина вложенности");
    }
    position open_pos = pos_;
    get(); // '{'
    node table = node::make_table();
    skip_ws();
    if (!eof() && peek() == '}') {
      get();
      return table;
    }
    while (true) {
      skip_ws();
      position key_pos = pos_;
      std::string key = parse_unquoted_key();
      skip_ws();
      if (eof() || peek() != ':') {
        throw syntax_error(pos_, "ожидалось ':' после ключа '" + key + "'");
      }
      get(); // ':'
      node val = parse_value(depth);
      if (!table.insert_if_absent(key, std::move(val))) {
        throw syntax_error(key_pos, "недопустимый дубликат ключа \"" + key + "\"");
      }
      skip_ws();
      if (eof()) {
        throw syntax_error(open_pos, "незакрытая таблица '{'");
      }
      char c = peek();
      if (c == '}') {
        get();
        return table;
      }
      if (c == ',') {
        position comma_pos = pos_;
        get();
        skip_ws();
        if (!eof() && peek() == '}') {
          throw syntax_error(comma_pos, "висячая запятая в таблице запрещена");
        }
        continue;
      }
      throw syntax_error(pos_, "ожидалась ',' или '}' в таблице");
    }
  }
};

} // namespace

node parse(std::string_view input, parse_options opts) {
  parser p(input, opts);
  return p.parse_document();
}

node parse(std::istream &in, parse_options opts) {
  std::ostringstream oss;
  oss << in.rdbuf();
  if (in.bad()) {
    throw error("ошибка чтения входного потока");
  }
  return parse(oss.str(), opts);
}

} // namespace jilog