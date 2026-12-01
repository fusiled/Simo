#include "Simo/core/Context.h"

#include <absl/container/inlined_vector.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <map>
#include <memory>
#include <utility>
#include <vector>

#include "Simo/core/Time.h"
#include "Simo/module/Module.h"

namespace Simo {

struct Context::EventQueue {
  using CallbackBatch = absl::InlinedVector<SimulationCallable, 4>;

  using BatchPtr = std::unique_ptr<CallbackBatch>;
  static constexpr size_t slots = 4096;
  static constexpr size_t mask = slots - 1;
  std::array<BatchPtr, slots> wheel{};
  std::array<uint64_t, 64> occupied{};
  uint64_t groups = 0;
  std::map<uint64_t, BatchPtr> overflow;
  std::vector<BatchPtr> spareBatches;

  bool empty() const { return groups == 0 && overflow.empty(); }

  void add(uint64_t now, uint64_t tick, const SimulationCallable& callback) {
    if (tick - now >= slots) {
      auto& batch = overflow[tick];
      if (!batch) batch = acquire_batch();
      batch->push_back(callback);
      return;
    }
    // A tick originally scheduled far ahead still owns its original FIFO.
    if (!overflow.empty() && tick >= overflow.begin()->first) {
      auto it = overflow.find(tick);
      if (it != overflow.end()) {
        it->second->push_back(callback);
        return;
      }
    }
    const size_t slot = tick & mask;
    auto& batch = wheel[slot];
    if (!batch) {
      batch = acquire_batch();
      occupied[slot / 64] |= uint64_t{1} << (slot % 64);
      groups |= uint64_t{1} << (slot / 64);
    }
    batch->push_back(callback);
  }

  uint64_t next(uint64_t now) const {
    if (!groups) return overflow.begin()->first;
    const size_t slot = now & mask;
    size_t g = slot / 64;
    uint64_t bits = occupied[g] & (~uint64_t{0} << (slot % 64));
    if (!bits) {
      const auto later = groups & (~uint64_t{1} << g);
      g = std::countr_zero(later ? later : groups);
      bits = occupied[g];
    }
    const size_t index = g * 64 + std::countr_zero(bits);
    const auto tick = now + ((index - slot) & mask);
    return overflow.empty() ? tick : std::min(tick, overflow.begin()->first);
  }

  BatchPtr take(uint64_t tick) {
    if (!overflow.empty() && overflow.begin()->first == tick)
      return std::move(overflow.extract(overflow.begin()).mapped());
    const size_t slot = tick & mask;
    const size_t g = slot / 64;
    occupied[g] &= ~(uint64_t{1} << (slot % 64));
    if (!occupied[g]) groups &= ~(uint64_t{1} << g);
    return std::move(wheel[slot]);
  }

  std::unique_ptr<CallbackBatch> acquire_batch() {
    if (spareBatches.empty()) {
      return std::make_unique<CallbackBatch>();
    }
    auto batch = std::move(spareBatches.back());
    spareBatches.pop_back();
    return batch;
  }
};

Context::Context() : eventQueue(std::make_unique<EventQueue>()) {}

Context::~Context() = default;

InitializationStatus Context::initialize() {
  // TODO add failure returns upon initialization. Need to propagate the error
  //  to the caller of run* methods, maybe with an expected<>, or by throwing
  //  an exception
  InitializationStatus status(nullptr);
  for (auto& [module, params] : modules) {
    if (const auto module_status = module->initialize(*this, *params);
        !module_status.success()) {
      status.emplace_sub_error(module_status);
    }
  }

  state = status.success() ? State::RUNNING : State::ERROR;
  return status;
}

std::expected<Context::RunStatus, InitializationStatus> Context::run(
    const Time& time_delta) {
  const Time final_time = currentTime + time_delta;
  return run_at(final_time);
}

std::expected<Context::RunStatus, InitializationStatus> Context::run_at(
    const Time& final_time) {
  if (state == State::INITIALIZATION) {
    if (const auto status = initialize(); !status.success()) {
      return std::unexpected(status);
    }
  }
  state = State::RUNNING;
  SIMO_ASSERT(final_time > currentTime);
  while (!eventQueue->empty()) {
    const uint64_t next_tick = eventQueue->next(currentTime.to_picoseconds());
    if (next_tick > final_time.to_picoseconds()) {
      // Next scheduled event is beyond final time.
      // Stop at the desired time
      currentTime = final_time;
      return RunStatus::EVENTS_IN_QUEUE;
    }
    // Advance time to next tick
    currentTime = Time(next_tick);
    auto batch = eventQueue->take(next_tick);
    for (const auto& task : *batch) {
      task(currentTime);
    }
    batch->clear();
    eventQueue->spareBatches.push_back(std::move(batch));
  }
  state = State::STOPPED;
  return RunStatus::STOPPED;
}

void Context::schedule_at(const Time& time_target,
                          const SimulationCallable& callable) {
  SIMO_ASSERT(state == State::INITIALIZATION || time_target > currentTime);
  eventQueue->add(currentTime.to_picoseconds(), time_target.to_picoseconds(),
                  callable);
}

void Context::schedule_at(const Time& time_target,
                          const std::function<void()>& callable) {
  schedule_at(time_target, [callable](const Time) { callable(); });
}

void Context::schedule_in(const Time& time_delta,
                          const SimulationCallable& callable) {
  schedule_at(currentTime + time_delta, callable);
}

void Context::schedule_in(const Time& time_delta,
                          const std::function<void()>& callable) {
  schedule_in(time_delta, [callable](const Time) { callable(); });
}

Context::State Context::get_state() const { return state; }

Time Context::current_time() const { return currentTime; }

void Context::add(Module& m, Parameters& p) { modules.emplace_back(&m, &p); }

void Context::remove(const Module& m) {
  std::erase_if(modules, [&m](const auto& m_el) { return m_el.first == &m; });
}

}  // namespace Simo
