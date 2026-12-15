#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace wavebench {

class error : public std::runtime_error {
public:
  using std::runtime_error::runtime_error;
};

class config_error : public error {
public:
  using error::error;
};

class numerics_error : public error {
public:
  numerics_error(const std::string &msg, std::size_t region_id, std::size_t step,
                 std::size_t node_i, std::size_t node_j)
      : error(msg + " (region=" + std::to_string(region_id) + ", step=" + std::to_string(step) +
              ", node=(" + std::to_string(node_i) + "," + std::to_string(node_j) + "))"),
        region_id_(region_id), step_(step), node_i_(node_i), node_j_(node_j) {}

  std::size_t region_id() const noexcept { return region_id_; }
  std::size_t step() const noexcept { return step_; }
  std::size_t node_i() const noexcept { return node_i_; }
  std::size_t node_j() const noexcept { return node_j_; }

private:
  std::size_t region_id_;
  std::size_t step_;
  std::size_t node_i_;
  std::size_t node_j_;
};

//  раевые услови€ (І4, T = v mod 3):
//   0 Ч жЄстка€ заделка (u = 0 на границе)
//   1 Ч отражающие границы (du/dn = 0, зеркальные фиктивные узлы) Ч ¬ј–»јЌ“ v = 1
//   2 Ч периодические (тор)
enum class boundary_mode : int { dirichlet = 0, neumann_reflect = 1, periodic = 2 };

// ƒекомпозици€ сетки (І4, G = (v + 2) mod 2):
//   0 Ч горизонтальные полосы
//   1 Ч пр€моугольные блоки (шахматна€ сетка областей Bx x By) Ч ¬ј–»јЌ“ v = 1
enum class decomposition_mode : int { horizontal_strips = 0, rectangular_blocks = 1 };

//  ритерий останова (І4, S = (v + 3) mod 2):
//   0 Ч только лимит max_steps (и кнопка stop()) Ч ¬ј–»јЌ“ v = 1
//   1 Ч ранний останов при max|u| < eps_amp или лимит max_steps
enum class stop_mode : int { max_steps_only = 0, amplitude_threshold = 1 };

using field_fn = std::function<double(double x, double y)>;

// ’ук дл€ детерминированной инъекции аварии (NaN/Inf) в тестах (І5.1.12):
// вызываетс€ после вычислени€ узла (i, j) в области region_id на шаге step (1-based)
using numerics_inject_fn = std::function<void(std::size_t region_id, std::size_t step,
                                              std::size_t i, std::size_t j, double &val)>;

struct config {
  std::size_t grid_w = 256;
  std::size_t grid_h = 256;
  double rho = 0.5;   // параметр  уранта c*dt/dx <= 1/sqrt(2)
  double gamma = 0.0; // затухание: H = 0 -> gamma = 0 (вариант v = 1)

  field_fn initial;      // u^0(x, y)
  field_fn initial_prev; // u^{-1}(x, y); если пусто, берЄтс€ initial (нулева€ нач. скорость)

  // ѕараметры варианта v = 1 по умолчанию:
  boundary_mode boundary = boundary_mode::neumann_reflect;                   // T = 1
  decomposition_mode decomposition = decomposition_mode::rectangular_blocks; // G = 1
  std::size_t num_threads = 4; // W = 0 -> фиксированно 4
  std::size_t blocks_x = 0;    // 0 = подобрать автоматически по числу потоков
  std::size_t blocks_y = 0;    // 0 = подобрать автоматически по числу потоков

  stop_mode stop_policy = stop_mode::max_steps_only; // S = 0
  double eps_amp = 0.0;

  std::size_t snapshot_interval = 16; // K = 16 (каждые 16 шагов -> frame_NNNN.bin)
  std::filesystem::path snapshot_dir; // если не пусто Ч пишем автоматические снимки

  numerics_inject_fn inject_hook; // дл€ теста 12 (инъекци€ NaN)
};

// —нимок кадра с диска в пам€ть (дл€ верификации раунд-трипа І3.4)
struct snapshot_data {
  std::uint32_t version = 1;
  std::uint32_t width = 0;
  std::uint32_t height = 0;
  std::uint32_t step = 0;
  std::vector<double> values;
};

snapshot_data load_snapshot(const std::filesystem::path &file);

class bench {
public:
  explicit bench(config cfg);
  ~bench();

  bench(const bench &) = delete;
  bench &operator=(const bench &) = delete;
  bench(bench &&) noexcept;
  bench &operator=(bench &&) noexcept;

  // Ѕлокирующий прогон на max_steps шагов (либо до stop() / критери€ S / аварии)
  void run(std::size_t max_steps);

  //  ооперативный останов из другого потока (C5)
  void stop() noexcept;

  // —охранить текущий кадр в бинарный файл (формат І3.4); вне активного run() (C6)
  void snapshot(const std::filesystem::path &file) const;

  // “екущий слой u^n построчно [j * grid_w + i]; вне активного run() (C6)
  const std::vector<double> &field() const;

  // ¬ычисление полной дискретной энергии возбуждени€ E^n (І2)
  double energy() const;

  std::size_t steps_done() const noexcept;

  struct metrics {
    std::size_t steps = 0;
    std::size_t threads = 0;
    std::size_t regions = 0;
    double initial_energy = 0.0;
    double final_energy = 0.0;
    double max_amplitude = 0.0;
  };

  metrics stats() const;

private:
  struct impl;
  std::unique_ptr<impl> impl_;
};

} // namespace wavebench