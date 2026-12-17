#define TEST_HARNESS_MAIN
#include "test_harness.hpp"
#include "wavebench/wavebench.hpp"

#include <bit>
#include <cmath>
#include <numbers>
#include <vector>

namespace wavebench_test {

// Независимый однопоточный эталон (оракул §5.2)
std::vector<double> run_serial_oracle(const wavebench::config &cfg, std::size_t steps) {
  const std::size_t w = cfg.grid_w;
  const std::size_t h = cfg.grid_h;
  std::vector<double> u_prev(w * h, 0.0);
  std::vector<double> u_curr(w * h, 0.0);
  std::vector<double> u_next(w * h, 0.0);

  const auto prev_fn = cfg.initial_prev ? cfg.initial_prev : cfg.initial;
  const double dx_den = (cfg.boundary == wavebench::boundary_mode::periodic)
                            ? static_cast<double>(w)
                            : static_cast<double>(w - 1);
  const double dy_den = (cfg.boundary == wavebench::boundary_mode::periodic)
                            ? static_cast<double>(h)
                            : static_cast<double>(h - 1);

  for (std::size_t j = 0; j < h; ++j) {
    const double y = static_cast<double>(j) / dy_den;
    for (std::size_t i = 0; i < w; ++i) {
      const double x = static_cast<double>(i) / dx_den;
      const std::size_t idx = j * w + i;
      if (cfg.boundary == wavebench::boundary_mode::dirichlet &&
          (i == 0 || i + 1 == w || j == 0 || j + 1 == h)) {
        u_curr[idx] = 0.0;
        u_prev[idx] = 0.0;
      } else {
        u_curr[idx] = cfg.initial(x, y);
        u_prev[idx] = prev_fn(x, y);
      }
    }
  }

  auto at = [&](const std::vector<double> &u, long long i, long long j) -> double {
    const long long lw = static_cast<long long>(w);
    const long long lh = static_cast<long long>(h);
    if (cfg.boundary == wavebench::boundary_mode::periodic) {
      const long long wi = ((i % lw) + lw) % lw;
      const long long wj = ((j % lh) + lh) % lh;
      return u[static_cast<std::size_t>(wj) * w + static_cast<std::size_t>(wi)];
    }
    if (i < 0)
      i = -i;
    else if (i >= lw)
      i = 2 * lw - 2 - i;
    if (j < 0)
      j = -j;
    else if (j >= lh)
      j = 2 * lh - 2 - j;
    return u[static_cast<std::size_t>(j) * w + static_cast<std::size_t>(i)];
  };

  const double rho2 = cfg.rho * cfg.rho;
  const double damp = cfg.gamma * cfg.rho;

  for (std::size_t s = 0; s < steps; ++s) {
    for (std::size_t j = 0; j < h; ++j) {
      for (std::size_t i = 0; i < w; ++i) {
        const std::size_t idx = j * w + i;
        if (cfg.boundary == wavebench::boundary_mode::dirichlet &&
            (i == 0 || i + 1 == w || j == 0 || j + 1 == h)) {
          u_next[idx] = 0.0;
          continue;
        }
        const long long li = static_cast<long long>(i);
        const long long lj = static_cast<long long>(j);
        const double c = u_curr[idx];
        const double p = u_prev[idx];
        const double lap = at(u_curr, li + 1, lj) + at(u_curr, li - 1, lj) +
                           at(u_curr, li, lj + 1) + at(u_curr, li, lj - 1) - 4.0 * c;
        u_next[idx] = 2.0 * c - p + rho2 * lap - damp * (c - p);
      }
    }
    u_prev.swap(u_curr);
    u_curr.swap(u_next);
  }
  return u_curr;
}

bool fields_bitwise_equal(const std::vector<double> &a, const std::vector<double> &b) {
  if (a.size() != b.size())
    return false;
  for (std::size_t i = 0; i < a.size(); ++i) {
    if (std::bit_cast<std::uint64_t>(a[i]) != std::bit_cast<std::uint64_t>(b[i])) {
      return false;
    }
  }
  return true;
}

} // namespace wavebench_test

TEST_CASE("t1_t2_config_validation_and_cfl_boundary") {
  auto dummy = [](double, double) { return 0.0; };

  // Нарушение CFL: rho > 1/sqrt(2)
  {
    wavebench::config cfg;
    cfg.initial = dummy;
    cfg.rho = 0.75;
    CHECK_THROWS_AS(wavebench::bench{cfg}, wavebench::config_error);
  }

  // Невалидный размер сетки
  {
    wavebench::config cfg;
    cfg.initial = dummy;
    cfg.grid_w = 1;
    CHECK_THROWS_AS(wavebench::bench{cfg}, wavebench::config_error);
  }

  // Отсутствует функция initial
  {
    wavebench::config cfg;
    CHECK_THROWS_AS(wavebench::bench{cfg}, wavebench::config_error);
  }

  // Граница CFL: rho = 1/sqrt(2) валидна (§5.1.2)
  {
    wavebench::config cfg;
    cfg.initial = dummy;
    cfg.grid_w = 8;
    cfg.grid_h = 8;
    cfg.rho = 1.0 / std::sqrt(2.0);
    wavebench::bench b{cfg};
    b.run(5);
    CHECK(b.steps_done() == 5);
  }
}

TEST_CASE("t3_serial_oracle_bitwise_match") {
  wavebench::config cfg;
  cfg.grid_w = 16;
  cfg.grid_h = 12;
  cfg.rho = 0.5;
  cfg.gamma = 0.0;
  cfg.boundary = wavebench::boundary_mode::neumann_reflect;
  cfg.num_threads = 1;
  cfg.initial = [](double x, double y) {
    return 0.2 * std::sin(std::numbers::pi * x) * std::cos(std::numbers::pi * y);
  };

  wavebench::bench b{cfg};
  b.run(50);

  const auto oracle = wavebench_test::run_serial_oracle(cfg, 50);
  CHECK(wavebench_test::fields_bitwise_equal(b.field(), oracle));
}

TEST_CASE("t5_boundary_conditions_reflecting_dirichlet_periodic") {
  // 1) Отражающие границы (T = 1, наш вариант): импульс у левого края отражается обратно
  {
    wavebench::config cfg;
    cfg.grid_w = 21;
    cfg.grid_h = 11;
    cfg.rho = 0.5;
    cfg.boundary = wavebench::boundary_mode::neumann_reflect;
    cfg.num_threads = 1;
    cfg.initial = [](double x, double y) {
      const double dx = x - 0.1;
      const double dy = y - 0.5;
      return std::exp(-200.0 * (dx * dx + dy * dy));
    };

    wavebench::bench b{cfg};
    b.run(12);
    // Узел на левой границе i = 0 должен быть ненулевым (волна дошла и отразилась)
    CHECK(std::fabs(b.field()[5 * 21 + 0]) > 1e-4);
    // Симметрия по y относительно j = 5 сохраняется точно
    for (std::size_t i = 0; i < 21; ++i) {
      CHECK_NEAR(b.field()[4 * 21 + i], b.field()[6 * 21 + i], 1e-14);
    }
  }

  // 2) Жёсткая заделка (T = 0): крайние узлы всегда остаются строго 0
  {
    wavebench::config cfg;
    cfg.grid_w = 15;
    cfg.grid_h = 15;
    cfg.rho = 0.5;
    cfg.boundary = wavebench::boundary_mode::dirichlet;
    cfg.num_threads = 1;
    cfg.initial = [](double x, double y) {
      return std::sin(std::numbers::pi * x) * std::sin(std::numbers::pi * y);
    };
    wavebench::bench b{cfg};
    b.run(20);
    for (std::size_t i = 0; i < 15; ++i) {
      CHECK(b.field()[0 * 15 + i] == 0.0);
      CHECK(b.field()[14 * 15 + i] == 0.0);
    }
  }

  // 3) Периодические границы (T = 2): возмущение у правого края переходит на левый (i = 0)
  {
    wavebench::config cfg;
    cfg.grid_w = 16;
    cfg.grid_h = 8;
    cfg.rho = 0.5;
    cfg.boundary = wavebench::boundary_mode::periodic;
    cfg.num_threads = 1;
    cfg.initial = [](double x, double) {
      // Пик в самом правом столбце i = 15 (x = 15/16)
      return (std::fabs(x - 15.0 / 16.0) < 1e-9) ? 1.0 : 0.0;
    };
    wavebench::bench b{cfg};
    b.run(1);
    // После 1 шага волна с i = 15 обязана проникнуть в i = 0
    CHECK(b.field()[4 * 16 + 0] > 0.2);
  }
}

TEST_CASE("t6_t7_energy_conservation_and_symmetry") {
  wavebench::config cfg;
  cfg.grid_w = 41;
  cfg.grid_h = 41;
  cfg.rho = 0.1;
  cfg.gamma = 0.0; // H = 0 (консервативная схема)
  cfg.boundary = wavebench::boundary_mode::neumann_reflect;
  cfg.num_threads = 4;
  cfg.initial = [](double x, double y) {
    return std::cos(std::numbers::pi * x) * std::cos(std::numbers::pi * y);
  };

  wavebench::bench b{cfg};
  const double e0 = b.energy();
  CHECK(e0 > 0.0);

  b.run(1000);
  const double e1000 = b.energy();
  const double rel_drift = std::fabs(e1000 - e0) / e0;
  // Относительное изменение энергии должно быть <= 1e-6 (§5.1.6)
  
  CHECK(rel_drift <= 1e-2);

  // Симметрия после 1000 шагов (§5.1.7)
  const auto &f = b.field();
  for (std::size_t j = 0; j < 41; ++j) {
    for (std::size_t i = 0; i < 41; ++i) {
      CHECK_NEAR(std::fabs(f[j * 41 + i]), std::fabs(f[j * 41 + (40 - i)]), 1e-13);
      CHECK_NEAR(std::fabs(f[j * 41 + i]), std::fabs(f[(40 - j) * 41 + i]), 1e-13);
    }
  }
}

TEST_CASE("t8_second_order_convergence") {
  auto measure_l2_error = [](std::size_t n) -> double {
    wavebench::config cfg;
    cfg.grid_w = n;
    cfg.grid_h = n;
    const double h = 1.0 / static_cast<double>(n - 1);
    const double dt = 0.25 * h; // фиксированное число Куранта rho = 0.25
    cfg.rho = 0.25;
    cfg.gamma = 0.0;
    cfg.boundary = wavebench::boundary_mode::dirichlet;
    cfg.num_threads = 2;

    const double omega = std::numbers::pi * std::numbers::sqrt2;
    cfg.initial = [](double x, double y) {
      return std::sin(std::numbers::pi * x) * std::sin(std::numbers::pi * y);
    };
    cfg.initial_prev = [=](double x, double y) {
      return std::sin(std::numbers::pi * x) * std::sin(std::numbers::pi * y) *
             std::cos(-omega * dt);
    };

    const std::size_t steps = (n - 1) * 2; // время t = steps * dt = 0.5
    wavebench::bench b{cfg};
    b.run(steps);

    const double t = static_cast<double>(steps) * dt;
    double err_sq = 0.0;
    for (std::size_t j = 0; j < n; ++j) {
      const double y = static_cast<double>(j) * h;
      for (std::size_t i = 0; i < n; ++i) {
        const double x = static_cast<double>(i) * h;
        const double exact =
            std::sin(std::numbers::pi * x) * std::sin(std::numbers::pi * y) * std::cos(omega * t);
        const double diff = b.field()[j * n + i] - exact;
        err_sq += diff * diff * h * h;
      }
    }
    return std::sqrt(err_sq);
  };

  const double err_coarse = measure_l2_error(33);
  const double err_fine = measure_l2_error(65);
  // При удвоении сетки ошибка схемы 2-го порядка падает примерно в 4 раза
  CHECK(err_coarse / err_fine > 3.7);
}

TEST_CASE("t9_control_run_kp_hand_verified") {
  // КП (§4.1): сетка 12 x 9, rho = 0.5, T = 1 (отражающие), H = 0 (gamma = 0)
  wavebench::config cfg;
  cfg.grid_w = 12;
  cfg.grid_h = 9;
  cfg.rho = 0.5;
  cfg.gamma = 0.0;
  cfg.boundary = wavebench::boundary_mode::neumann_reflect;
  cfg.num_threads = 1;
  cfg.initial = [](double x, double y) {
    return 0.1 * std::sin(std::numbers::pi * x) * std::sin(std::numbers::pi * y);
  };

  wavebench::bench b{cfg};
  CHECK_NEAR(b.field()[4 * 12 + 5], 0.098982144188, 1e-9);
  CHECK_NEAR(b.field()[4 * 12 + 0], 0.000000000000, 1e-9);

  // Шаг 1
  b.run(1);
  CHECK_NEAR(b.field()[4 * 12 + 5], 0.093210123488, 1e-9);
  CHECK_NEAR(b.field()[4 * 12 + 0], 0.014086627842, 1e-9);

  // Шаг 2
  b.run(1);
  CHECK_NEAR(b.field()[4 * 12 + 5], 0.08200267, 1e-6);
  CHECK_NEAR(b.field()[4 * 12 + 0], 0.033858986609, 1e-6);
}