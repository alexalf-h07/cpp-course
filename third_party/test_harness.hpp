#pragma once

#include <exception>
#include <functional>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace harness {

struct test_case {
  std::string name;
  std::function<void()> fn;
};

inline std::vector<test_case> &registry() {
  static std::vector<test_case> tests;
  return tests;
}

struct registrar {
  registrar(const char *name, std::function<void()> fn) {
    registry().push_back({name, std::move(fn)});
  }
};

inline void fail(const char *expr, const char *file, int line) {
  std::ostringstream oss;
  oss << file << ":" << line << ": check failed: " << expr;
  throw std::runtime_error(oss.str());
}

} // namespace harness

#define CONCAT_IMPL(a, b) a##b
#define CONCAT(a, b) CONCAT_IMPL(a, b)

#define TEST_CASE(name)                                                                            \
  static void CONCAT(test_fn_, __LINE__)();                                                        \
  static ::harness::registrar CONCAT(test_reg_, __LINE__)(name, CONCAT(test_fn_, __LINE__));       \
  static void CONCAT(test_fn_, __LINE__)()

#define CHECK(expr)                                                                                \
  do {                                                                                             \
    if (!(expr)) {                                                                                 \
      ::harness::fail(#expr, __FILE__, __LINE__);                                                  \
    }                                                                                              \
  } while (false)

#define CHECK_THROWS_AS(expr, exc_type)                                                            \
  do {                                                                                             \
    bool caught_expected = false;                                                                  \
    try {                                                                                          \
      (void)(expr);                                                                                \
    } catch (const exc_type &) {                                                                   \
      caught_expected = true;                                                                      \
    } catch (...) {                                                                                \
    }                                                                                              \
    if (!caught_expected) {                                                                        \
      ::harness::fail("expected exception " #exc_type " in " #expr, __FILE__, __LINE__);           \
    }                                                                                              \
  } while (false)

inline int run_all_tests() {
  std::size_t passed = 0;
  std::size_t failed = 0;
  for (const auto &t : harness::registry()) {
    try {
      t.fn();
      ++passed;
    } catch (const std::exception &e) {
      ++failed;
      std::cerr << "[FAIL] " << t.name << " -> " << e.what() << "\n";
    } catch (...) {
      ++failed;
      std::cerr << "[FAIL] " << t.name << " -> unknown exception\n";
    }
  }
  std::cout << "Passed: " << passed << ", Failed: " << failed << "\n";
  return failed == 0 ? 0 : 1;
}