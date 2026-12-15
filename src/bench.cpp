#include "scheme.hpp"
#include "wavebench/wavebench.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <iomanip>
#include <mutex>
#include <sstream>
#include <thread>
#include <vector>

namespace wavebench {

namespace detail {
void write_snapshot_file(const std::filesystem::path &file, std::uint32_t width,
                         std::uint32_t height, std::uint32_t step,
                         const std::vector<double> &values);
} // namespace detail

namespace {

struct region_box {
  std::size_t id = 0;
  std::size_t x0 = 0;
  std::size_t x1 = 0;
  std::size_t y0 = 0;
  std::size_t y1 = 0;
};

// Деление отрезка [0, total) на parts частей с равномерным распределением остатка
std::pair<std::size_t, std::size_t> split_range(std::size_t total, std::size_t parts,
                                                std::size_t idx) noexcept {
  const std::size_t base = total / parts;
  const std::size_t rem = total % parts;
  const std::size_t start = idx * base + std::min(idx, rem);
  const std::size_t len = base + (idx < rem ? 1 : 0);
  return {start, start + len};
}

std::vector<region_box> build_regions(const config &cfg) {
  std::vector<region_box> regions;

  if (cfg.decomposition == decomposition_mode::horizontal_strips) {
    const std::size_t wanted = (cfg.blocks_y > 0) ? cfg.blocks_y : cfg.num_threads;
    const std::size_t strips = std::max<std::size_t>(1, std::min(wanted, cfg.grid_h));
    regions.reserve(strips);
    for (std::size_t by = 0; by < strips; ++by) {
      const auto [y0, y1] = split_range(cfg.grid_h, strips, by);
      regions.push_back(region_box{by, 0, cfg.grid_w, y0, y1});
    }
    return regions;
  }

  // G = 1 (вариант v = 1): декомпозиция на прямоугольные блоки Bx x By
  std::size_t bx = cfg.blocks_x;
  std::size_t by = cfg.blocks_y;
  if (bx == 0 || by == 0) {
    const std::size_t target = std::max<std::size_t>(1, cfg.num_threads);
    // Подбираем делители target, максимально близкие к квадрату
    std::size_t best_x = 1;
    for (std::size_t d = 1; d * d <= target; ++d) {
      if (target % d == 0) {
        best_x = d;
      }
    }
    by = best_x;
    bx = target / best_x;
  }

  bx = std::max<std::size_t>(1, std::min(bx, cfg.grid_w));
  by = std::max<std::size_t>(1, std::min(by, cfg.grid_h));

  regions.reserve(bx * by);
  std::size_t id = 0;
  for (std::size_t j = 0; j < by; ++j) {
    const auto [y0, y1] = split_range(cfg.grid_h, by, j);
    for (std::size_t i = 0; i < bx; ++i) {
      const auto [x0, x1] = split_range(cfg.grid_w, bx, i);
      regions.push_back(region_box{id++, x0, x1, y0, y1});
    }
  }
  return regions;
}

// Фазовый барьер на std::mutex + std::condition_variable с защитой от spurious wakeup
class phase_barrier {
public:
  explicit phase_barrier(std::size_t count) : threshold_(count), waiting_(0), generation_(0) {}

  void arrive_and_wait() {
    std::unique_lock<std::mutex> lock(mtx_);
    const std::size_t gen = generation_;
    if (++waiting_ == threshold_) {
      waiting_ = 0;
      ++generation_;
      cv_.notify_all();
    } else {
      cv_.wait(lock, [this, gen] { return generation_ != gen; });
    }
  }

private:
  std::size_t threshold_;
  std::size_t waiting_;
  std::size_t generation_;
  std::mutex mtx_;
  std::condition_variable cv_;
};

void atomic_update_max(std::atomic<double> &target, double candidate) noexcept {
  double current = target.load(std::memory_order_relaxed);
  while (candidate > current &&
         !target.compare_exchange_weak(current, candidate, std::memory_order_relaxed,
                                       std::memory_order_relaxed)) {
  }
}

std::filesystem::path format_frame_path(const std::filesystem::path &dir, std::size_t step) {
  std::ostringstream oss;
  oss << "frame_" << std::setw(4) << std::setfill('0') << step << ".bin";
  return dir / oss.str();
}

} // namespace

struct bench::impl {
  config cfg;
  std::vector<region_box> regions;

  std::vector<double> u_prev;
  std::vector<double> u_curr;
  std::vector<double> u_next;

  std::size_t steps = 0;
  double initial_energy = 0.0;
  double last_max_amp = 0.0;

  std::atomic<bool> stop_flag{false};
  std::atomic<bool> running{false};

  explicit impl(config c) : cfg(std::move(c)) {
    detail::validate_config(cfg);
    regions = build_regions(cfg);

    const std::size_t total = cfg.grid_w * cfg.grid_h;
    u_prev.resize(total, 0.0);
    u_curr.resize(total, 0.0);
    u_next.resize(total, 0.0);

    const field_fn &prev_fn = cfg.initial_prev ? cfg.initial_prev : cfg.initial;
    const double denom_x = (cfg.boundary == boundary_mode::periodic)
                               ? static_cast<double>(cfg.grid_w)
                               : static_cast<double>(cfg.grid_w - 1);
    const double denom_y = (cfg.boundary == boundary_mode::periodic)
                               ? static_cast<double>(cfg.grid_h)
                               : static_cast<double>(cfg.grid_h - 1);

    for (std::size_t j = 0; j < cfg.grid_h; ++j) {
      const double y = static_cast<double>(j) / denom_y;
      for (std::size_t i = 0; i < cfg.grid_w; ++i) {
        const double x = static_cast<double>(i) / denom_x;
        const std::size_t idx = j * cfg.grid_w + i;

        if (cfg.boundary == boundary_mode::dirichlet &&
            (i == 0 || i + 1 == cfg.grid_w || j == 0 || j + 1 == cfg.grid_h)) {
          u_curr[idx] = 0.0;
          u_prev[idx] = 0.0;
        } else {
          u_curr[idx] = cfg.initial(x, y);
          u_prev[idx] = prev_fn(x, y);
        }

        if (!std::isfinite(u_curr[idx]) || !std::isfinite(u_prev[idx])) {
          throw config_error("initial profile produced non-finite value");
        }
      }
    }

    initial_energy =
        detail::compute_energy(u_prev, u_curr, cfg.grid_w, cfg.grid_h, cfg.rho, cfg.boundary);
    last_max_amp = detail::subgrid_max_abs(u_curr, cfg.grid_w, 0, cfg.grid_w, 0, cfg.grid_h);
  }
};

bench::bench(config cfg) : impl_(std::make_unique<impl>(std::move(cfg))) {}

bench::~bench() = default;
bench::bench(bench &&) noexcept = default;
bench &bench::operator=(bench &&) noexcept = default;

void bench::stop() noexcept { impl_->stop_flag.store(true, std::memory_order_release); }

void bench::run(std::size_t max_steps) {
  bool expected = false;
  if (!impl_->running.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) {
    throw error("bench::run() is already active");
  }

  struct running_guard {
    std::atomic<bool> &flag;
    ~running_guard() { flag.store(false, std::memory_order_release); }
  } guard{impl_->running};

  // Сбрасываем предыдущий stop_flag при новом запуске run() (C7)
  impl_->stop_flag.store(false, std::memory_order_release);

  if (max_steps == 0) {
    return;
  }

  const std::size_t worker_count = impl_->cfg.num_threads;
  // +1 участник барьера — главный координатор (поток, вызвавший run)
  phase_barrier step_done_barrier(worker_count + 1);
  phase_barrier next_step_barrier(worker_count + 1);

  std::atomic<std::size_t> next_region_idx{0};
  std::atomic<std::size_t> current_step_num{impl_->steps + 1};
  std::atomic<bool> terminate_workers{false};
  std::atomic<double> step_max_amp{0.0};

  // Диагностика первой численной аварии (C4)
  std::atomic<bool> has_numerics_fault{false};
  std::mutex fault_mtx;
  std::size_t fault_region = 0;
  std::size_t fault_step = 0;
  std::size_t fault_i = 0;
  std::size_t fault_j = 0;

  auto worker_fn = [&]() {
    while (true) {
      const std::size_t step_num = current_step_num.load(std::memory_order_acquire);

      // Динамический разбор областей текущего шага (C1, C8)
      while (true) {
        const std::size_t r_idx = next_region_idx.fetch_add(1, std::memory_order_relaxed);
        if (r_idx >= impl_->regions.size()) {
          break;
        }
        const region_box &box = impl_->regions[r_idx];
        std::size_t bad_i = 0;
        std::size_t bad_j = 0;

        const bool ok = detail::step_subgrid(
            impl_->u_prev, impl_->u_curr, impl_->u_next, impl_->cfg.grid_w, impl_->cfg.grid_h,
            box.x0, box.x1, box.y0, box.y1, impl_->cfg.rho, impl_->cfg.gamma, impl_->cfg.boundary,
            box.id, step_num, impl_->cfg.inject_hook, bad_i, bad_j);
        if (!ok) {
          std::lock_guard<std::mutex> lk(fault_mtx);
          if (!has_numerics_fault.exchange(true, std::memory_order_acq_rel)) {
            fault_region = box.id;
            fault_step = step_num;
            fault_i = bad_i;
            fault_j = bad_j;
          }
        } else if (impl_->cfg.stop_policy == stop_mode::amplitude_threshold) {
          const double local_max = detail::subgrid_max_abs(impl_->u_next, impl_->cfg.grid_w, box.x0,
                                                           box.x1, box.y0, box.y1);
          atomic_update_max(step_max_amp, local_max);
        }
      }

      // Фаза 1: все рабочие потоки закончили текущий шаг (C2)
      step_done_barrier.arrive_and_wait();

      // Фаза 2: ждём решения координатора (сдвиг слоёв, снимки, критерий останова)
      next_step_barrier.arrive_and_wait();

      if (terminate_workers.load(std::memory_order_acquire)) {
        break;
      }
    }
  };

  std::vector<std::thread> workers;
  workers.reserve(worker_count);
  for (std::size_t t = 0; t < worker_count; ++t) {
    workers.emplace_back(worker_fn);
  }

  std::size_t steps_in_call = 0;
  while (true) {
    // Ждём завершения вычислений всеми рабочими потоками на текущем шаге
    step_done_barrier.arrive_and_wait();

    bool should_stop = false;
    if (has_numerics_fault.load(std::memory_order_acquire)) {
      should_stop = true;
    } else {
      // Атомарный сдвиг трёх буферов слоёв вне параллельной секции (C2)
      impl_->u_prev.swap(impl_->u_curr);
      impl_->u_curr.swap(impl_->u_next);
      ++impl_->steps;
      ++steps_in_call;

      if (impl_->cfg.stop_policy == stop_mode::amplitude_threshold) {
        impl_->last_max_amp = step_max_amp.load(std::memory_order_relaxed);
      }

      // Снимки кадров каждые K шагов — строго вне параллельной части шага (§3.3)
      if (!impl_->cfg.snapshot_dir.empty() && impl_->cfg.snapshot_interval > 0 &&
          (impl_->steps % impl_->cfg.snapshot_interval) == 0) {
        const auto frame_path = format_frame_path(impl_->cfg.snapshot_dir, impl_->steps);
        detail::write_snapshot_file(frame_path, static_cast<std::uint32_t>(impl_->cfg.grid_w),
                                    static_cast<std::uint32_t>(impl_->cfg.grid_h),
                                    static_cast<std::uint32_t>(impl_->steps), impl_->u_curr);
      }

      if (steps_in_call >= max_steps || impl_->stop_flag.load(std::memory_order_acquire) ||
          (impl_->cfg.stop_policy == stop_mode::amplitude_threshold &&
           impl_->last_max_amp < impl_->cfg.eps_amp)) {
        should_stop = true;
      }
    }

    if (should_stop) {
      terminate_workers.store(true, std::memory_order_release);
      next_step_barrier.arrive_and_wait();
      break;
    }

    // Готовим состояние к следующему шагу до освобождения рабочих потоков
    next_region_idx.store(0, std::memory_order_relaxed);
    step_max_amp.store(0.0, std::memory_order_relaxed);
    current_step_num.store(impl_->steps + 1, std::memory_order_release);
    next_step_barrier.arrive_and_wait();
  }

  for (auto &w : workers) {
    if (w.joinable()) {
      w.join();
    }
  }

  if (has_numerics_fault.load(std::memory_order_acquire)) {
    throw numerics_error("non-finite value detected during step", fault_region, fault_step, fault_i,
                         fault_j);
  }

  if (impl_->cfg.stop_policy != stop_mode::amplitude_threshold) {
    impl_->last_max_amp = detail::subgrid_max_abs(impl_->u_curr, impl_->cfg.grid_w, 0,
                                                  impl_->cfg.grid_w, 0, impl_->cfg.grid_h);
  }
}

void bench::snapshot(const std::filesystem::path &file) const {
  if (impl_->running.load(std::memory_order_acquire)) {
    throw error("snapshot() cannot be called while run() is active");
  }
  detail::write_snapshot_file(file, static_cast<std::uint32_t>(impl_->cfg.grid_w),
                              static_cast<std::uint32_t>(impl_->cfg.grid_h),
                              static_cast<std::uint32_t>(impl_->steps), impl_->u_curr);
}

const std::vector<double> &bench::field() const {
  if (impl_->running.load(std::memory_order_acquire)) {
    throw error("field() cannot be called while run() is active");
  }
  return impl_->u_curr;
}

double bench::energy() const {
  if (impl_->running.load(std::memory_order_acquire)) {
    throw error("energy() cannot be called while run() is active");
  }
  return detail::compute_energy(impl_->u_prev, impl_->u_curr, impl_->cfg.grid_w, impl_->cfg.grid_h,
                                impl_->cfg.rho, impl_->cfg.boundary);
}

std::size_t bench::steps_done() const noexcept { return impl_->steps; }

bench::metrics bench::stats() const {
  if (impl_->running.load(std::memory_order_acquire)) {
    throw error("stats() cannot be called while run() is active");
  }
  metrics m;
  m.steps = impl_->steps;
  m.threads = impl_->cfg.num_threads;
  m.regions = impl_->regions.size();
  m.initial_energy = impl_->initial_energy;
  m.final_energy = energy();
  m.max_amplitude = impl_->last_max_amp;
  return m;
}

} // namespace wavebench