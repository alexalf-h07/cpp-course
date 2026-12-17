#include "scheme.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace wavebench::detail {

namespace {

inline double sample_node(const std::vector<double> &u, std::size_t w, std::size_t h, long long i,
                          long long j, boundary_mode mode) noexcept {
  const long long lw = static_cast<long long>(w);
  const long long lh = static_cast<long long>(h);

  if (mode == boundary_mode::periodic) {
    const long long wi = ((i % lw) + lw) % lw;
    const long long wj = ((j % lh) + lh) % lh;
    return u[static_cast<std::size_t>(wj) * w + static_cast<std::size_t>(wi)];
  }

  // Отражающие границы (T = 1, du/dn = 0): зеркальные фиктивные узлы
  long long ri = i;
  long long rj = j;
  if (ri < 0) {
    ri = (lw > 1) ? -ri : 0;
  } else if (ri >= lw) {
    ri = (lw > 1) ? (2 * lw - 2 - ri) : 0;
  }

  if (rj < 0) {
    rj = (lh > 1) ? -rj : 0;
  } else if (rj >= lh) {
    rj = (lh > 1) ? (2 * lh - 2 - rj) : 0;
  }

  return u[static_cast<std::size_t>(rj) * w + static_cast<std::size_t>(ri)];
}

} // namespace

void validate_config(const config &cfg) {
  if (cfg.grid_w < 2 || cfg.grid_h < 2) {
    throw config_error("grid dimensions must be at least 2x2");
  }
  if (!cfg.initial) {
    throw config_error("initial field function must be provided");
  }
  if (!std::isfinite(cfg.rho) || cfg.rho <= 0.0) {
    throw config_error("Courant number rho must be positive and finite");
  }
  // Условие устойчивости двумерной схемы «крест»: rho <= 1 / sqrt(2)
  constexpr double kMaxCfl = std::numbers::sqrt2 / 2.0; // 1 / sqrt(2)
  // Небольшой допуск 1e-15 только для представления константы double(1.0 / std::sqrt(2.0))
  if (cfg.rho > kMaxCfl + 1e-15) {
    throw config_error("CFL condition violated: rho must be <= 1/sqrt(2)");
  }
  if (!std::isfinite(cfg.gamma) || cfg.gamma < 0.0) {
    throw config_error("damping gamma must be non-negative and finite");
  }
  if (cfg.num_threads == 0) {
    throw config_error("num_threads must be >= 1");
  }
  if (cfg.stop_policy == stop_mode::amplitude_threshold &&
      (!std::isfinite(cfg.eps_amp) || cfg.eps_amp < 0.0)) {
    throw config_error("eps_amp must be non-negative and finite");
  }
}

bool step_subgrid(const std::vector<double> &u_prev, const std::vector<double> &u_curr,
                  std::vector<double> &u_next, std::size_t grid_w, std::size_t grid_h,
                  std::size_t x0, std::size_t x1, std::size_t y0, std::size_t y1, double rho,
                  double gamma, boundary_mode boundary, std::size_t region_id, std::size_t step_num,
                  const numerics_inject_fn &inject_hook, std::size_t &bad_i, std::size_t &bad_j) {
  const double rho2 = rho * rho;
  const double damp = gamma * rho;

  for (std::size_t j = y0; j < y1; ++j) {
    for (std::size_t i = x0; i < x1; ++i) {
      const std::size_t idx = j * grid_w + i;

      // При жёсткой заделке (T = 0) граничные узлы закреплены (u = 0) и не обновляются (§4.2.4)
      if (boundary == boundary_mode::dirichlet &&
          (i == 0 || i + 1 == grid_w || j == 0 || j + 1 == grid_h)) {
        double val = 0.0;
        if (inject_hook) {
          inject_hook(region_id, step_num, i, j, val);
        }
        if (!std::isfinite(val)) {
          bad_i = i;
          bad_j = j;
          return false;
        }
        u_next[idx] = val;
        continue;
      }

      const long long li = static_cast<long long>(i);
      const long long lj = static_cast<long long>(j);

      const double c = u_curr[idx];
      const double prev = u_prev[idx];
      const double right = sample_node(u_curr, grid_w, grid_h, li + 1, lj, boundary);
      const double left = sample_node(u_curr, grid_w, grid_h, li - 1, lj, boundary);
      const double down = sample_node(u_curr, grid_w, grid_h, li, lj + 1, boundary);
      const double up = sample_node(u_curr, grid_w, grid_h, li, lj - 1, boundary);

      const double laplacian = right + left + down + up - 4.0 * c;
      double next_val = 2.0 * c - prev + rho2 * laplacian - damp * (c - prev);

      if (inject_hook) {
        inject_hook(region_id, step_num, i, j, next_val);
      }

      if (!std::isfinite(next_val)) {
        bad_i = i;
        bad_j = j;
        return false;
      }

      u_next[idx] = next_val;
    }
  }
  return true;
}

double compute_energy(const std::vector<double> &u_prev, const std::vector<double> &u_curr,
                      std::size_t grid_w, std::size_t grid_h, double rho, boundary_mode boundary) {
  double sum = 0.0;
  for (std::size_t j = 0; j < grid_h; ++j) {
    const double wy =
        (boundary == boundary_mode::neumann_reflect && (j == 0 || j + 1 == grid_h)) ? 0.5 : 1.0;
    for (std::size_t i = 0; i < grid_w; ++i) {
      const double wx =
          (boundary == boundary_mode::neumann_reflect && (i == 0 || i + 1 == grid_w)) ? 0.5 : 1.0;

      const std::size_t idx = j * grid_w + i;
      const double v = (u_curr[idx] - u_prev[idx]) / rho;

      double du_dx = 0.0;
      double du_dy = 0.0;
      const long long li = static_cast<long long>(i);
      const long long lj = static_cast<long long>(j);

      if (boundary == boundary_mode::dirichlet) {
        const double xr = (i + 1 < grid_w) ? u_curr[idx + 1] : 0.0;
        const double xl = (i > 0) ? u_curr[idx - 1] : 0.0;
        const double yd = (j + 1 < grid_h) ? u_curr[idx + grid_w] : 0.0;
        const double yu = (j > 0) ? u_curr[idx - grid_w] : 0.0;
        du_dx = xr - xl;
        du_dy = yd - yu;
      } else {
        const double xr = sample_node(u_curr, grid_w, grid_h, li + 1, lj, boundary);
        const double xl = sample_node(u_curr, grid_w, grid_h, li - 1, lj, boundary);
        const double yd = sample_node(u_curr, grid_w, grid_h, li, lj + 1, boundary);
        const double yu = sample_node(u_curr, grid_w, grid_h, li, lj - 1, boundary);
        du_dx = xr - xl;
        du_dy = yd - yu;
      }

      sum += wx * wy * (0.5 * v * v + 0.125 * (du_dx * du_dx + du_dy * du_dy));
    }
  }
  return sum;
}
double subgrid_max_abs(const std::vector<double> &u_curr, std::size_t grid_w, std::size_t x0,
                       std::size_t x1, std::size_t y0, std::size_t y1) {
  double max_val = 0.0;
  for (std::size_t j = y0; j < y1; ++j) {
    for (std::size_t i = x0; i < x1; ++i) {
      max_val = std::max(max_val, std::fabs(u_curr[j * grid_w + i]));
    }
  }
  return max_val;
}

} // namespace wavebench::detail