#include "Simo/core/Context.h"

#include <absl/container/flat_hash_map.h>
#include <absl/container/inlined_vector.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <ranges>
#include <utility>
#include <vector>

#include "Simo/core/Time.h"
#include "Simo/core/internal/RadixHeap.h"
#include "Simo/module/Module.h"

namespace Simo {

struct Context::EventQueue {
  static constexpr std::size_t inlineCapacity = 4;
  using CallbackBatch = absl::InlinedVector<SimulationCallable, inlineCapacity>;

  Internal::RadixHeap ticks;
  absl::flat_hash_map<uint64_t, CallbackBatch> tasks;
  std::vector<CallbackBatch> spareBatches;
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
  // Need to add all the times in order to the heap
  std::vector<uint64_t> all_ticks;
  all_ticks.reserve(eventQueue->tasks.size());
  for (const auto tick : eventQueue->tasks | std::views::keys) {
    all_ticks.push_back(tick);
  }
  std::ranges::sort(all_ticks);
  for (const auto tick : all_ticks) {
    eventQueue->ticks.push(tick);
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
  while (!eventQueue->ticks.empty()) {
    const uint64_t next_tick = eventQueue->ticks.peek();
    if (next_tick > final_time.to_picoseconds()) {
      // Next scheduled event is beyond final time.
      // Stop at the desired time
      currentTime = final_time;
      return RunStatus::EVENTS_IN_QUEUE;
    }
    // Advance time to next tick
    currentTime = Time(next_tick);
    // Callbacks can grow the map, so detach the current batch before dispatch.
    if (auto batch = eventQueue->tasks.extract(next_tick); !batch.empty()) {
      for (const auto& task : batch.mapped()) {
        task(currentTime);
      }
      // Only batches that outgrew inline storage have a buffer to reuse.
      if (batch.mapped().capacity() > EventQueue::inlineCapacity) {
        batch.mapped().clear();
        eventQueue->spareBatches.push_back(std::move(batch.mapped()));
      }
    }
    eventQueue->ticks.pop();
  }
  state = State::STOPPED;
  return RunStatus::STOPPED;
}

void Context::schedule_at(const Time& time_target,
                          const SimulationCallable& callable) {
  SIMO_ASSERT(state == State::INITIALIZATION || time_target > currentTime);
  const auto tick = time_target.to_picoseconds();
  auto [it, inserted] = eventQueue->tasks.try_emplace(tick);
  if (inserted && !eventQueue->spareBatches.empty()) {
    it->second = std::move(eventQueue->spareBatches.back());
    eventQueue->spareBatches.pop_back();
  }
  it->second.emplace_back(callable);
  if (state != State::INITIALIZATION && inserted) {
    // New tick to add to the event heap
    eventQueue->ticks.push(tick);
  }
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
