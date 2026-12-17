#pragma once

#include "wavebench/wavebench.hpp"

#include <cstddef>
#include <vector>

namespace wavebench::detail {

// Проверяет корректность параметров конфигурации (CFL, размеры сетки и т.д.)
void validate_config(const config &cfg);

// Вычисляет один шаг схемы «крест» для прямоугольной подобласти [x0, x1) x [y0, y1).
// Читает только из u_prev (u^{n-1}) и u_curr (u^n), пишет только в u_next (u^{n+1}).
// Возвращает false, если обнаружен NaN/Inf, записывая координаты в bad_i, bad_j.
bool step_subgrid(const std::vector<double> &u_prev, const std::vector<double> &u_curr,
                  std::vector<double> &u_next, std::size_t grid_w, std::size_t grid_h,
                  std::size_t x0, std::size_t x1, std::size_t y0, std::size_t y1, double rho,
                  double gamma, boundary_mode boundary, std::size_t region_id, std::size_t step_num,
                  const numerics_inject_fn &inject_hook, std::size_t &bad_i, std::size_t &bad_j);

// Полная дискретная энергия E^n (§2) по слоям u_{n-1} и u_n (считаем v = (u^n - u^{n-1}) / rho)
double compute_energy(const std::vector<double> &u_prev, const std::vector<double> &u_curr,
                      std::size_t grid_w, std::size_t grid_h, double rho, boundary_mode boundary);

// Максимальное отклонение max |u^n[i][j]| в подобласти [x0, x1) x [y0, y1)
double subgrid_max_abs(const std::vector<double> &u_curr, std::size_t grid_w, std::size_t x0,
                       std::size_t x1, std::size_t y0, std::size_t y1);

} // namespace wavebench::detail