#pragma once

#include <exception>
#include <functional>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace test_harness {

struct assertion_error : std::runtime_error {
  using std::runtime_error::runtime_error;
};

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
    registry().push_back(test_case{name, std::move(fn)});
  }
};

inline void fail(const char *expr, const char *file, int line) {
  std::ostringstream oss;
  oss << file << ":" << line << ": check failed: " << expr;
  throw assertion_error(oss.str());
}

inline int run_all() {
  int passed = 0;
  int failed = 0;
  for (const auto &t : registry()) {
    try {
      t.fn();
      ++passed;
    } catch (const std::exception &ex) {
      ++failed;
      std::cerr << "[FAIL] " << t.name << ": " << ex.what() << "\n";
    } catch (...) {
      ++failed;
      std::cerr << "[FAIL] " << t.name << ": unknown exception\n";
    }
  }
  std::cout << "Passed: " << passed << ", Failed: " << failed << "\n";
  return failed == 0 ? 0 : 1;
}

} // namespace test_harness

#define TH_CONCAT_IMPL(a, b) a##b
#define TH_CONCAT(a, b) TH_CONCAT_IMPL(a, b)

#define TEST_CASE(name)                                                        \
  static void TH_CONCAT(th_test_fn_, __LINE__)();                              \
  static ::test_harness::registrar TH_CONCAT(th_test_reg_, __LINE__)(          \
      name, &TH_CONCAT(th_test_fn_, __LINE__));                                \
  static void TH_CONCAT(th_test_fn_, __LINE__)()

#define CHECK(expr)                                                            \
  do {                                                                         \
    if (!(expr)) {                                                             \
      ::test_harness::fail(#expr, __FILE__, __LINE__);                         \
    }                                                                          \
  } while (false)

#define CHECK_THROWS_AS(expr, exc_type)                                        \
  do {                                                                         \
    bool th_caught_ = false;                                                   \
    try {                                                                      \
      (void)(expr);                                                            \
    } catch (const exc_type &) {                                               \
      th_caught_ = true;                                                       \
    } catch (...) {                                                            \
      ::test_harness::fail(#expr " threw unexpected type", __FILE__,           \
                           __LINE__);                                          \
    }                                                                          \
    if (!th_caught_) {                                                         \
      ::test_harness::fail(#expr " did not throw " #exc_type, __FILE__,        \
                           __LINE__);                                          \
    }                                                                          \
  } while (false)

#ifdef TEST_HARNESS_MAIN
int main() { return ::test_harness::run_all(); }
#endif