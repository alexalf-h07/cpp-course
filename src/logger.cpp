#include "io_util.hpp"
#include "lablog/lablog.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <deque>
#include <map>
#include <unordered_map>

namespace lablog {

namespace {

constexpr std::array<std::uint8_t, 4> kMagic = {'L', 'A', 'B', 'L'};
constexpr std::uint32_t kFormatVersion = 1;
constexpr std::size_t kFileHeaderSize = 16;
constexpr std::size_t kRecordHeaderSize = 8; // u32 len + u32 fletcher32 (R = 0)
constexpr std::uint8_t kOpRecord = 0x01;
constexpr std::uint8_t kOpErase = 0x02;

void append_u32_le(std::vector<std::uint8_t> &out, std::uint32_t v) {
  out.push_back(static_cast<std::uint8_t>(v & 0xFFU));
  out.push_back(static_cast<std::uint8_t>((v >> 8U) & 0xFFU));
  out.push_back(static_cast<std::uint8_t>((v >> 16U) & 0xFFU));
  out.push_back(static_cast<std::uint8_t>((v >> 24U) & 0xFFU));
}

std::uint32_t read_u32_le(const std::uint8_t *p) noexcept {
  return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8U) |
         (static_cast<std::uint32_t>(p[2]) << 16U) | (static_cast<std::uint32_t>(p[3]) << 24U);
}

std::vector<std::uint8_t> make_file_header() {
  std::vector<std::uint8_t> buf;
  buf.reserve(kFileHeaderSize);
  buf.insert(buf.end(), kMagic.begin(), kMagic.end());
  append_u32_le(buf, kFormatVersion);
  buf.resize(kFileHeaderSize, 0x00);
  return buf;
}

void validate_file_header(std::span<const std::uint8_t> data, const std::string &filename) {
  if (data.size() < kFileHeaderSize) {
    throw corrupt_error(filename + ": truncated file header", 0);
  }
  if (!std::equal(kMagic.begin(), kMagic.end(), data.begin())) {
    throw corrupt_error(filename + ": invalid magic bytes", 0);
  }
  const std::uint32_t ver = read_u32_le(data.data() + 4);
  if (ver != kFormatVersion) {
    throw unknown_version(filename + ": unsupported format version", ver, 4);
  }
  for (std::size_t i = 8; i < kFileHeaderSize; ++i) {
    if (data[i] != 0x00) {
      throw corrupt_error(filename + ": non-zero reserved header bytes", i);
    }
  }
}

std::vector<std::uint8_t> encode_record_frame(const label_t &label, const value_t &value) {
  std::vector<std::uint8_t> payload;
  payload.reserve(1 + 4 + label.size() + 4 + value.size());
  payload.push_back(kOpRecord);
  append_u32_le(payload, static_cast<std::uint32_t>(label.size()));
  payload.insert(payload.end(), label.begin(), label.end());
  append_u32_le(payload, static_cast<std::uint32_t>(value.size()));
  payload.insert(payload.end(), value.begin(), value.end());

  const std::uint32_t crc = fletcher32(payload);
  std::vector<std::uint8_t> frame;
  frame.reserve(kRecordHeaderSize + payload.size());
  append_u32_le(frame, static_cast<std::uint32_t>(payload.size()));
  append_u32_le(frame, crc);
  frame.insert(frame.end(), payload.begin(), payload.end());
  return frame;
}

std::vector<std::uint8_t> encode_erase_frame(const label_t &label) {
  std::vector<std::uint8_t> payload;
  payload.reserve(1 + 4 + label.size());
  payload.push_back(kOpErase);
  append_u32_le(payload, static_cast<std::uint32_t>(label.size()));
  payload.insert(payload.end(), label.begin(), label.end());

  const std::uint32_t crc = fletcher32(payload);
  std::vector<std::uint8_t> frame;
  frame.reserve(kRecordHeaderSize + payload.size());
  append_u32_le(frame, static_cast<std::uint32_t>(payload.size()));
  append_u32_le(frame, crc);
  frame.insert(frame.end(), payload.begin(), payload.end());
  return frame;
}

struct decoded_op {
  std::uint8_t op = 0;
  label_t label;
  value_t value;
};

decoded_op parse_payload(std::span<const std::uint8_t> payload, std::uint64_t record_offset) {
  if (payload.empty()) {
    throw corrupt_error("empty record payload", record_offset);
  }
  const std::uint8_t op = payload[0];
  if (op != kOpRecord && op != kOpErase) {
    throw corrupt_error("unknown operation tag in payload", record_offset);
  }
  if (payload.size() < 5) {
    throw corrupt_error("truncated label length in payload", record_offset);
  }
  const std::uint32_t label_len = read_u32_le(payload.data() + 1);
  if (payload.size() < 5ULL + label_len) {
    throw corrupt_error("truncated label bytes in payload", record_offset);
  }
  label_t label(reinterpret_cast<const char *>(payload.data() + 5), label_len);

  if (op == kOpErase) {
    if (payload.size() != 5ULL + label_len) {
      throw corrupt_error("trailing bytes in erase payload", record_offset);
    }
    return decoded_op{kOpErase, std::move(label), {}};
  }

  const std::size_t val_len_pos = 5 + label_len;
  if (payload.size() < val_len_pos + 4ULL) {
    throw corrupt_error("truncated value length in payload", record_offset);
  }
  const std::uint32_t val_len = read_u32_le(payload.data() + val_len_pos);
  if (payload.size() != val_len_pos + 4ULL + val_len) {
    throw corrupt_error("invalid total record payload size", record_offset);
  }
  value_t value(reinterpret_cast<const char *>(payload.data() + val_len_pos + 4), val_len);
  return decoded_op{kOpRecord, std::move(label), std::move(value)};
}

struct disk_location {
  bool in_summary = false;
  std::uint64_t offset = 0;
  std::uint32_t frame_size = 0;
};

struct snapshot_bundle {
  std::vector<std::uint8_t> bytes;
  std::map<label_t, disk_location> new_locations;
};

} // namespace

struct logger::impl {
  std::filesystem::path dir;
  std::filesystem::path journal_path;
  std::filesystem::path summary_path;
  config cfg;

  // Индекс актуальных ключей (отсортирован по label для детерминированного обхода и prefix_range)
  std::map<label_t, disk_location> index;

  // FIFO-кэш значений в ОЗУ (M = 1)
  std::unordered_map<label_t, value_t> ram_cache;
  std::deque<label_t> fifo_order;
  std::size_t ram_used_bytes = 0;

  std::size_t journal_bytes = 0;
  std::size_t ops_since_compact = 0;

  explicit impl(std::filesystem::path directory, config c)
      : dir(std::move(directory)), journal_path(dir / "journal.bin"),
        summary_path(dir / "summary.bin"), cfg(std::move(c)) {
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    if (ec) {
      throw io_error("failed to create directory: " + dir.string(), ec.value());
    }

    // Удаляем возможные недописанные временные файлы после аварийного завершения
    std::filesystem::remove(dir / "summary.bin.tmp", ec);
    std::filesystem::remove(dir / "journal.bin.tmp", ec);

    recover();
  }

  std::size_t entry_ram_cost(const label_t &k, const value_t &v) const noexcept {
    return k.size() + v.size() + sizeof(void *) * 4;
  }

  void cache_put_fifo(const label_t &key, const value_t &val) {
    auto existing = ram_cache.find(key);
    if (existing != ram_cache.end()) {
      ram_used_bytes -= entry_ram_cost(key, existing->second);
      existing->second = val;
      ram_used_bytes += entry_ram_cost(key, val);
      evict_if_needed();
      return;
    }

    const std::size_t cost = entry_ram_cost(key, val);
    if (cfg.ram_limit == 0 || cost > cfg.ram_limit) {
      ram_cache.clear();
      fifo_order.clear();
      ram_used_bytes = 0;
      return;
    }

    while (!fifo_order.empty() && ram_used_bytes + cost > cfg.ram_limit) {
      const label_t oldest = std::move(fifo_order.front());
      fifo_order.pop_front();
      auto it = ram_cache.find(oldest);
      if (it != ram_cache.end()) {
        ram_used_bytes -= entry_ram_cost(it->first, it->second);
        ram_cache.erase(it);
      }
    }

    ram_cache.emplace(key, val);
    fifo_order.push_back(key);
    ram_used_bytes += cost;
  }

  void evict_if_needed() {
    while (!fifo_order.empty() && ram_used_bytes > cfg.ram_limit) {
      const label_t oldest = std::move(fifo_order.front());
      fifo_order.pop_front();
      auto it = ram_cache.find(oldest);
      if (it != ram_cache.end()) {
        ram_used_bytes -= entry_ram_cost(it->first, it->second);
        ram_cache.erase(it);
      }
    }
  }

  void cache_erase(const label_t &key) {
    auto it = ram_cache.find(key);
    if (it != ram_cache.end()) {
      ram_used_bytes -= entry_ram_cost(it->first, it->second);
      ram_cache.erase(it);
      auto qit = std::find(fifo_order.begin(), fifo_order.end(), key);
      if (qit != fifo_order.end()) {
        fifo_order.erase(qit);
      }
    }
  }

  value_t read_from_disk(const disk_location &loc) const {
    const auto &file_path = loc.in_summary ? summary_path : journal_path;
    const auto bytes = detail::read_file_bytes(file_path);
    if (loc.offset + loc.frame_size > bytes.size() || loc.frame_size < kRecordHeaderSize) {
      throw corrupt_error("stored record offset out of bounds", loc.offset);
    }
    const std::uint8_t *ptr = bytes.data() + loc.offset;
    const std::uint32_t payload_len = read_u32_le(ptr);
    const std::uint32_t stored_crc = read_u32_le(ptr + 4);
    if (kRecordHeaderSize + payload_len != loc.frame_size) {
      throw corrupt_error("frame size mismatch on disk read", loc.offset);
    }
    std::span<const std::uint8_t> payload(ptr + kRecordHeaderSize, payload_len);
    if (fletcher32(payload) != stored_crc) {
      throw corrupt_error("checksum mismatch on disk read", loc.offset);
    }
    decoded_op op = parse_payload(payload, loc.offset);
    if (op.op != kOpRecord) {
      throw corrupt_error("expected record frame on disk read", loc.offset);
    }
    return op.value;
  }

  void replay_file(const std::filesystem::path &path, bool is_summary, bool allow_tail_truncate) {
    const auto bytes = detail::read_file_bytes(path);
    validate_file_header(bytes, path.filename().string());

    std::size_t pos = kFileHeaderSize;
    while (pos < bytes.size()) {
      const std::size_t remaining = bytes.size() - pos;
      if (remaining < kRecordHeaderSize) {
        if (allow_tail_truncate) {
          detail::truncate_file_synced(path, pos);
          break;
        }
        throw corrupt_error(path.filename().string() + ": truncated record header", pos);
      }

      const std::uint32_t payload_len = read_u32_le(bytes.data() + pos);
      const std::uint32_t expected_crc = read_u32_le(bytes.data() + pos + 4);
      const std::size_t frame_size = kRecordHeaderSize + static_cast<std::size_t>(payload_len);

      if (remaining < frame_size) {
        if (allow_tail_truncate) {
          detail::truncate_file_synced(path, pos);
          break;
        }
        throw corrupt_error(path.filename().string() + ": truncated record payload", pos);
      }

      std::span<const std::uint8_t> payload(bytes.data() + pos + kRecordHeaderSize, payload_len);
      const std::uint32_t actual_crc = fletcher32(payload);
      if (actual_crc != expected_crc) {
        throw corrupt_error(path.filename().string() + ": Fletcher-32 mismatch", pos);
      }

      decoded_op op = parse_payload(payload, pos);
      if (op.op == kOpRecord) {
        index[op.label] = disk_location{is_summary, static_cast<std::uint64_t>(pos),
                                        static_cast<std::uint32_t>(frame_size)};
        cache_put_fifo(op.label, op.value);
      } else {
        index.erase(op.label);
        cache_erase(op.label);
      }

      if (!is_summary) {
        ++ops_since_compact;
      }
      pos += frame_size;
    }

    if (!is_summary) {
      journal_bytes = pos;
    }
  }

  void recover() {
    if (std::filesystem::exists(summary_path)) {
      replay_file(summary_path, /*is_summary=*/true, /*allow_tail_truncate=*/false);
    }

    if (std::filesystem::exists(journal_path)) {
      replay_file(journal_path, /*is_summary=*/false, /*allow_tail_truncate=*/true);
    } else {
      const auto hdr = make_file_header();
      detail::write_new_file_synced(journal_path, hdr, nullptr);
      journal_bytes = hdr.size();
    }
  }

  snapshot_bundle build_snapshot(bool target_is_summary) const {
    snapshot_bundle bundle;
    bundle.bytes = make_file_header();

    for (const auto &[label, loc] : index) {
      value_t val;
      auto cit = ram_cache.find(label);
      if (cit != ram_cache.end()) {
        val = cit->second;
      } else {
        val = read_from_disk(loc);
      }

      const auto frame = encode_record_frame(label, val);
      const std::uint64_t new_offset = bundle.bytes.size();
      const auto frame_size = static_cast<std::uint32_t>(frame.size());
      bundle.bytes.insert(bundle.bytes.end(), frame.begin(), frame.end());
      bundle.new_locations.emplace(label, disk_location{target_is_summary, new_offset, frame_size});
    }

    return bundle;
  }
};

logger::logger(std::filesystem::path dir, config cfg)
    : impl_(std::make_unique<impl>(std::move(dir), std::move(cfg))) {}

logger::~logger() = default;
logger::logger(logger &&) noexcept = default;
logger &logger::operator=(logger &&) noexcept = default;

std::optional<value_t> logger::record(label_t label, value_t value) {
  std::optional<value_t> previous = read(label);

  const auto frame = encode_record_frame(label, value);
  const std::uint64_t offset = impl_->journal_bytes;

  // Политика F = 0: sync после каждой мутации
  detail::append_bytes(impl_->journal_path, frame, /*do_sync=*/true, impl_->cfg.fail_hook);

  impl_->journal_bytes += frame.size();
  impl_->index[label] = disk_location{false, offset, static_cast<std::uint32_t>(frame.size())};
  impl_->cache_put_fifo(label, value);
  ++impl_->ops_since_compact;

  // Политика T = 1: автоуплотнение при достижении порога операций внутри мутаций
  if (impl_->cfg.compact_ops_threshold > 0 &&
      impl_->ops_since_compact >= impl_->cfg.compact_ops_threshold) {
    compact();
  }

  return previous;
}

std::optional<value_t> logger::read(const label_t &label) const {
  auto idx_it = impl_->index.find(label);
  if (idx_it == impl_->index.end()) {
    return std::nullopt;
  }

  auto cache_it = impl_->ram_cache.find(label);
  if (cache_it != impl_->ram_cache.end()) {
    return cache_it->second;
  }

  // Промах кэша: читаем с диска и помещаем в FIFO-кэш (C2, M = 1)
  value_t val = impl_->read_from_disk(idx_it->second);
  impl_->cache_put_fifo(label, val);
  return val;
}

std::optional<value_t> logger::erase(const label_t &label) {
  std::optional<value_t> previous = read(label);
  if (!previous.has_value()) {
    return std::nullopt;
  }

  const auto frame = encode_erase_frame(label);

  // Политика F = 0: sync после каждой мутации
  detail::append_bytes(impl_->journal_path, frame, /*do_sync=*/true, impl_->cfg.fail_hook);

  impl_->journal_bytes += frame.size();
  impl_->index.erase(label);
  impl_->cache_erase(label);
  ++impl_->ops_since_compact;

  if (impl_->cfg.compact_ops_threshold > 0 &&
      impl_->ops_since_compact >= impl_->cfg.compact_ops_threshold) {
    compact();
  }

  return previous;
}

std::size_t logger::size() const noexcept { return impl_->index.size(); }

std::size_t logger::journal_size() const noexcept { return impl_->journal_bytes; }

std::size_t logger::cached_entries() const noexcept { return impl_->ram_cache.size(); }

void logger::summary() {
  auto snap = impl_->build_snapshot(/*target_is_summary=*/true);
  const auto tmp_path = impl_->dir / "summary.bin.tmp";
  detail::write_new_file_synced(tmp_path, snap.bytes, impl_->cfg.fail_hook);
  detail::atomic_replace(tmp_path, impl_->summary_path);
}

void logger::compact() {
  auto snap = impl_->build_snapshot(/*target_is_summary=*/false);
  const auto tmp_path = impl_->dir / "journal.bin.tmp";
  detail::write_new_file_synced(tmp_path, snap.bytes, impl_->cfg.fail_hook);
  detail::atomic_replace(tmp_path, impl_->journal_path);

  impl_->index = std::move(snap.new_locations);
  impl_->journal_bytes = snap.bytes.size();
  impl_->ops_since_compact = 0;

  // Устаревший summary.bin больше не нужен после полного уплотнения журнала
  std::error_code ec;
  std::filesystem::remove(impl_->summary_path, ec);
}

logger::iterator::iterator(const logger *owner, std::shared_ptr<const std::vector<label_t>> keys,
                           std::size_t idx)
    : owner_(owner), keys_(std::move(keys)), idx_(idx) {
  skip_erased();
}

void logger::iterator::skip_erased() {
  if (!owner_ || !keys_) {
    return;
  }
  while (idx_ < keys_->size() &&
         owner_->impl_->index.find((*keys_)[idx_]) == owner_->impl_->index.end()) {
    ++idx_;
  }
}

logger::iterator::value_type logger::iterator::operator*() const {
  const label_t &key = (*keys_)[idx_];
  auto val = owner_->read(key);
  if (!val.has_value()) {
    throw error("dereferencing iterator to erased key");
  }
  return {key, std::move(*val)};
}

logger::iterator &logger::iterator::operator++() {
  ++idx_;
  skip_erased();
  return *this;
}

logger::iterator logger::iterator::operator++(int) {
  iterator tmp = *this;
  ++(*this);
  return tmp;
}

bool logger::iterator::operator==(const iterator &other) const noexcept {
  const bool this_end = (!keys_ || idx_ >= keys_->size());
  const bool other_end = (!other.keys_ || other.idx_ >= other.keys_->size());
  if (this_end && other_end) {
    return owner_ == other.owner_;
  }
  return owner_ == other.owner_ && keys_ == other.keys_ && idx_ == other.idx_;
}

logger::iterator logger::begin() const {
  auto keys = std::make_shared<std::vector<label_t>>();
  keys->reserve(impl_->index.size());
  for (const auto &[k, _] : impl_->index) {
    keys->push_back(k);
  }
  return iterator(this, keys, 0);
}

logger::iterator logger::end() const { return iterator(this, nullptr, 0); }

logger::range_view logger::prefix_range(const std::string &prefix) const {
  auto keys = std::make_shared<std::vector<label_t>>();
  for (auto it = impl_->index.lower_bound(prefix); it != impl_->index.end(); ++it) {
    if (it->first.compare(0, prefix.size(), prefix) != 0) {
      break;
    }
    keys->push_back(it->first);
  }
  return range_view{iterator(this, keys, 0), iterator(this, keys, keys->size())};
}

} // namespace lablog