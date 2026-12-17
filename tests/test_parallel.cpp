#include "test_harness.hpp"
#include "wavebench/wavebench.hpp"

#include <atomic>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <future>
#include <numbers>
#include <thread>
#include <vector>

namespace wavebench_test {
std::vector<double> run_serial_oracle(const wavebench::config &cfg, std::size_t steps);
bool fields_bitwise_equal(const std::vector<double> &a, const std::vector<double> &b);
} // namespace wavebench_test

namespace {

struct temp_dir {
  std::filesystem::path path;

  temp_dir() {
    const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
    path = std::filesystem::temp_directory_path() / ("wavebench_test_" + std::to_string(now));
    std::filesystem::remove_all(path);
    std::filesystem::create_directories(path);
  }

  ~temp_dir() {
    std::error_code ec;
    std::filesystem::remove_all(path, ec);
  }
};

template <typename Fn>
void run_with_timeout(Fn &&fn, std::chrono::seconds limit = std::chrono::seconds(10)) {
  auto fut = std::async(std::launch::async, std::forward<Fn>(fn));
  const auto status = fut.wait_for(limit);
  CHECK(status == std::future_status::ready);
  fut.get();
}

} // namespace

TEST_CASE("t4_multithreaded_bitwise_equal_to_oracle") {
  wavebench::config base;
  base.grid_w = 128;
  base.grid_h = 96;
  base.rho = 0.5;
  base.gamma = 0.0;
  base.boundary = wavebench::boundary_mode::neumann_reflect;
  base.decomposition = wavebench::decomposition_mode::rectangular_blocks;
  base.initial = [](double x, double y) {
    return 0.5 * std::sin(2.0 * std::numbers::pi * x) * std::cos(3.0 * std::numbers::pi * y);
  };

  const auto oracle = wavebench_test::run_serial_oracle(base, 120);

  for (std::size_t threads : {1, 2, 4, 7}) {
    wavebench::config cfg = base;
    cfg.num_threads = threads;
    wavebench::bench b{cfg};
    b.run(120);
    CHECK(wavebench_test::fields_bitwise_equal(b.field(), oracle));
  }
}

TEST_CASE("t10_t14_early_stop_and_resume_determinism") {
  // Тест 10: ранний останов S (проверка режима amplitude_threshold с затуханием)
  {
    wavebench::config cfg;
    cfg.grid_w = 24;
    cfg.grid_h = 24;
    cfg.rho = 0.5;
    cfg.gamma = 0.2;
    cfg.stop_policy = wavebench::stop_mode::amplitude_threshold;
    cfg.eps_amp = 0.05;
    cfg.num_threads = 4;
    cfg.initial = [](double x, double y) {
      return 0.5 * std::cos(std::numbers::pi * x) * std::cos(std::numbers::pi * y);
    };

    wavebench::bench b{cfg};
    b.run(2000);
    CHECK(b.steps_done() < 2000);
    CHECK(b.stats().max_amplitude < 0.05);
  }

  // Тест 14 (C7): останов и повторный run() дают бит-в-бит результат непрерывного прогона
  {
    wavebench::config cfg;
    cfg.grid_w = 48;
    cfg.grid_h = 36;
    cfg.rho = 0.5;
    cfg.num_threads = 4;
    cfg.initial = [](double x, double y) {
      return std::cos(std::numbers::pi * x) * std::sin(std::numbers::pi * y);
    };

    wavebench::bench continuous{cfg};
    continuous.run(90);

    wavebench::bench split{cfg};
    split.run(25);
    split.run(35);
    split.run(30);

    CHECK(split.steps_done() == 90);
    CHECK(wavebench_test::fields_bitwise_equal(split.field(), continuous.field()));
  }
}

TEST_CASE("t11_t13_cooperative_stop_and_unbalanced_regions") {
  // Тест 11 (C5): кнопка stop() из другого потока + запрет field()/snapshot() во время run() (C6)
  run_with_timeout([]() {
    wavebench::config cfg;
    cfg.grid_w = 96;
    cfg.grid_h = 96;
    cfg.rho = 0.5;
    cfg.num_threads = 4;
    std::atomic<bool> started{false};
    std::atomic<bool> rejected_active_access{false};

    wavebench::bench *bench_ptr = nullptr;
    cfg.initial = [](double x, double y) { return std::sin(x + y); };
    cfg.inject_hook = [&](std::size_t, std::size_t step, std::size_t i, std::size_t j, double &) {
      if (step == 3 && i == 0 && j == 0 && !started.exchange(true)) {
        // Во время активного run() вызов field() обязан бросать исключение (C6)
        try {
          (void)bench_ptr->field();
        } catch (const wavebench::error &) {
          rejected_active_access.store(true);
        }
      }
    };

    wavebench::bench b{cfg};
    bench_ptr = &b;

    std::thread stopper([&]() {
      while (!started.load()) {
        std::this_thread::yield();
      }
      b.stop();
    });

    b.run(50000);
    stopper.join();

    CHECK(rejected_active_access.load());
    CHECK(b.steps_done() > 0);
    CHECK(b.steps_done() < 50000);
  });

  // Тест 13 (C8): потоков больше, чем областей, и областей больше, чем потоков
  run_with_timeout([]() {
    auto fn = [](double x, double y) { return x * y; };
    {
      wavebench::config cfg;
      cfg.grid_w = 4;
      cfg.grid_h = 4;
      cfg.num_threads = 8; // 8 потоков на сетку 4x4
      cfg.blocks_x = 2;
      cfg.blocks_y = 2; // 4 области < 8 потоков
      cfg.initial = fn;
      wavebench::bench b{cfg};
      b.run(20);
      CHECK(b.steps_done() == 20);
    }
    {
      wavebench::config cfg;
      cfg.grid_w = 32;
      cfg.grid_h = 32;
      cfg.num_threads = 2;
      cfg.blocks_x = 4;
      cfg.blocks_y = 4; // 16 областей > 2 потоков
      cfg.initial = fn;
      wavebench::bench b{cfg};
      b.run(20);
      CHECK(b.steps_done() == 20);
    }
  });
}

TEST_CASE("t12_numerics_fault_nan_injection_no_deadlock") {
  run_with_timeout([]() {
    wavebench::config cfg;
    cfg.grid_w = 32;
    cfg.grid_h = 32;
    cfg.rho = 0.5;
    cfg.num_threads = 4;
    cfg.blocks_x = 2;
    cfg.blocks_y = 2;
    cfg.initial = [](double x, double y) { return std::sin(x) * std::cos(y); };

    // На шаге 7 в узле (20, 20) (область 3) впрыскиваем NaN
    cfg.inject_hook = [](std::size_t, std::size_t step, std::size_t i, std::size_t j, double &val) {
      if (step == 7 && i == 20 && j == 20) {
        val = std::numeric_limits<double>::quiet_NaN();
      }
    };

    wavebench::bench b{cfg};
    bool caught = false;
    try {
      b.run(20);
    } catch (const wavebench::numerics_error &ex) {
      caught = true;
      CHECK(ex.step() == 7);
      CHECK(ex.region_id() == 3);
      CHECK(ex.node_i() == 20);
      CHECK(ex.node_j() == 20);
    }
    CHECK(caught);
  });
}

TEST_CASE("t15_t16_snapshots_roundtrip_and_metrics") {
  temp_dir tmp;
  wavebench::config cfg;
  cfg.grid_w = 20;
  cfg.grid_h = 15;
  cfg.rho = 0.5;
  cfg.num_threads = 4;
  cfg.snapshot_interval = 16; // K = 16 (вариант v = 1)
  cfg.snapshot_dir = tmp.path;
  cfg.initial = [](double x, double y) { return 0.3 * x + 0.7 * y; };

  wavebench::bench b{cfg};
  b.run(35);

  CHECK(b.steps_done() == 35);
  const auto st = b.stats();
  CHECK(st.steps == 35);
  CHECK(st.threads == 4);

  // Должны автоматически появиться снимки на шагах 16 и 32 (и не должно быть на шаге 35)
  CHECK(std::filesystem::exists(tmp.path / "frame_0016.bin"));
  CHECK(std::filesystem::exists(tmp.path / "frame_0032.bin"));
  CHECK(!std::filesystem::exists(tmp.path / "frame_0035.bin"));

  // Раунд-трип ручного снимка байт-в-байт (§3.4)
  const auto manual_snap = tmp.path / "manual.bin";
  b.snapshot(manual_snap);
  const auto loaded = wavebench::load_snapshot(manual_snap);
  CHECK(loaded.version == 1);
  CHECK(loaded.width == 20);
  CHECK(loaded.height == 15);
  CHECK(loaded.step == 35);
  CHECK(wavebench_test::fields_bitwise_equal(loaded.values, b.field()));

  // Неизвестная версия файла -> wavebench::error
  const auto bad_ver_file = tmp.path / "bad_ver.bin";
  {
    std::ifstream in(manual_snap, std::ios::binary);
    std::vector<char> raw(std::istreambuf_iterator<char>(in), {});
    raw[4] = 99; // меняем версию с 1 на 99
    std::ofstream out(bad_ver_file, std::ios::binary | std::ios::trunc);
    out.write(raw.data(), static_cast<std::streamsize>(raw.size()));
  }
  CHECK_THROWS_AS(wavebench::load_snapshot(bad_ver_file), wavebench::error);
}

TEST_CASE("t17_stress_8_threads_512x512") {
  wavebench::config cfg;
  cfg.grid_w = 512;
  cfg.grid_h = 512;
  cfg.rho = 0.5;
  cfg.num_threads = 8;
  cfg.initial = [](double x, double y) {
    return std::sin(std::numbers::pi * x) * std::sin(std::numbers::pi * y);
  };

  wavebench::bench b{cfg};
  b.run(200);
  CHECK(b.steps_done() == 200);
}