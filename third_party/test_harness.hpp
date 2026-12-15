#pragma once

#include <cmath>
#include <exception>
#include <functional>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace test_harness {

struct test_case {
  std::string name;
  std::function<void()> fn;
};

inline std::vector<test_case> &registry() {
  static std::vector<test_case> tests;
  return tests;
}

struct registrar {
  registrar(std::string name, std::function<void()> fn) {
    registry().push_back(test_case{std::move(name), std::move(fn)});
  }
};

struct assertion_failure : std::runtime_error {
  using std::runtime_error::runtime_error;
};

inline void fail_check(const char *expr, const char *file, int line) {
  std::ostringstream oss;
  oss << file << ":" << line << ": check failed: " << expr;
  throw assertion_failure(oss.str());
}

inline void fail_near(const char *expr_a, double a, double b, double eps, const char *file,
                      int line) {
  std::ostringstream oss;
  oss << file << ":" << line << ": check_near failed: " << expr_a << " (" << a << ") vs " << b
      << " (eps=" << eps << ")";
  throw assertion_failure(oss.str());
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

#define TH_CONCAT_INNER(a, b) a##b
#define TH_CONCAT(a, b) TH_CONCAT_INNER(a, b)

#define TEST_CASE(name)                                                                            \
  static void TH_CONCAT(th_test_fn_, __LINE__)();                                                  \
  static ::test_harness::registrar TH_CONCAT(th_reg_,                                              \
                                             __LINE__)(name, &TH_CONCAT(th_test_fn_, __LINE__));   \
  static void TH_CONCAT(th_test_fn_, __LINE__)()

#define CHECK(expr)                                                                                \
  do {                                                                                             \
    if (!(expr)) {                                                                                 \
      ::test_harness::fail_check(#expr, __FILE__, __LINE__);                                       \
    }                                                                                              \
  } while (false)

#define CHECK_NEAR(a, b, eps)                                                                      \
  do {                                                                                             \
    const double th_a_ = static_cast<double>(a);                                                   \
    const double th_b_ = static_cast<double>(b);                                                   \
    const double th_e_ = static_cast<double>(eps);                                                 \
    if (std::isnan(th_a_) || std::isnan(th_b_) || std::fabs(th_a_ - th_b_) > th_e_) {              \
      ::test_harness::fail_near(#a, th_a_, th_b_, th_e_, __FILE__, __LINE__);                      \
    }                                                                                              \
  } while (false)

#define CHECK_THROWS_AS(stmt, exc_type)                                                            \
  do {                                                                                             \
    bool th_caught_ = false;                                                                       \
    try {                                                                                          \
      (void)(stmt);                                                                                \
    } catch (const exc_type &) {                                                                   \
      th_caught_ = true;                                                                           \
    }                                                                                              \
    if (!th_caught_) {                                                                             \
      ::test_harness::fail_check(#stmt " throws " #exc_type, __FILE__, __LINE__);                  \
    }                                                                                              \
  } while (false)

#ifdef TEST_HARNESS_MAIN
int main() { return ::test_harness::run_all(); }
#endif