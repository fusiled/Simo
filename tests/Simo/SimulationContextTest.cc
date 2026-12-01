// Copyright 2026 Matteo Fusi and Contributors
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//    http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

#include <Simo/Simo.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "support/BoostInclude.h"

namespace Simo::Tests {
class InitTrackingModule final : public Simo::Module {
 public:
  Simo::InitializationStatus initialize(
      Simo::Context& sim_ctx_v, const Simo::Parameters& parameters) override {
    initialize_calls++;
    was_initialized = true;
    return Module::initialize(sim_ctx_v, parameters);
  }

  std::size_t initialize_calls{0};
  bool was_initialized{false};
};

class FailingInitModule final : public Simo::Module {
 public:
  Simo::InitializationStatus initialize(Simo::Context&,
                                        const Simo::Parameters&) override {
    initialize_calls++;
    return Simo::InitializationStatus(this, {"Initialization failed"});
  }

  std::size_t initialize_calls{0};
};

BOOST_AUTO_TEST_CASE(SimulationContextOneSchedule) {
  using Simo::Context;
  using Simo::Time;
  bool test = false;
  Context sim_ctx;
  constexpr uint64_t test_time = 1000;
  sim_ctx.schedule_at(Time(test_time), [&test, test_time](const Time t) {
    BOOST_CHECK_EQUAL(t.to_picoseconds(), test_time);
    test = true;
  });
  sim_ctx.run_at(Time(test_time));
  BOOST_CHECK_EQUAL(test, true);
}

BOOST_AUTO_TEST_CASE(SimulationContextNoRunUntilScheduledEvent) {
  using Simo::Context;
  using Simo::Time;
  bool test = false;
  Context sim_ctx;
  constexpr uint64_t test_time = 1000;
  sim_ctx.schedule_at(Time(test_time), [&test](Time) { test = true; });
  constexpr uint64_t run_until_time = 999;
  sim_ctx.run_at(Time(run_until_time));
  BOOST_CHECK_EQUAL(test, false);
}

BOOST_AUTO_TEST_CASE(
    SimulationContextScheduleMultipleEventsOutOfOrderBeforeInitialization) {
  using Simo::Context;
  using Simo::Time;
  bool first_call_executed = false;
  bool second_call_executed = false;
  Context sim_ctx;
  constexpr uint64_t test_time = 1000;
  sim_ctx.schedule_at(Time(test_time) * 2,
                      [&second_call_executed] { second_call_executed = true; });
  sim_ctx.schedule_at(Time(test_time), [&first_call_executed](const Time t) {
    BOOST_CHECK_EQUAL(t.to_picoseconds(), Time(test_time).to_picoseconds());
    first_call_executed = true;
  });
  constexpr uint64_t run_until_time = 1000;
  sim_ctx.run_at(Time(run_until_time));
  BOOST_CHECK_EQUAL(first_call_executed, true);
  BOOST_CHECK_EQUAL(second_call_executed, false);
}

BOOST_AUTO_TEST_CASE(ContextSchedulingRunAndStateTransitions) {
  using Simo::Context;
  using Simo::Time;

  Context sim_ctx;
  BOOST_CHECK(sim_ctx.get_state() == Context::State::INITIALIZATION);

  bool schedule_at_called = false;
  bool schedule_in_void_called = false;
  bool schedule_in_time_called = false;

  sim_ctx.schedule_at(Time(5), [&](const Time t) {
    BOOST_CHECK_EQUAL(t.to_picoseconds(), 5U);
    schedule_at_called = true;
  });

  sim_ctx.schedule_in(Time(3), [&]() {
    BOOST_CHECK_EQUAL(sim_ctx.current_time().to_picoseconds(), 3U);
    schedule_in_void_called = true;
  });

  sim_ctx.schedule_in(Time(4), [&](const Time t) {
    BOOST_CHECK_EQUAL(t.to_picoseconds(), 4U);
    schedule_in_time_called = true;
  });

  sim_ctx.run(Time(2));
  BOOST_CHECK_EQUAL(sim_ctx.current_time().to_picoseconds(), 2U);
  BOOST_CHECK_EQUAL(schedule_in_void_called, false);
  BOOST_CHECK_EQUAL(schedule_in_time_called, false);
  BOOST_CHECK_EQUAL(schedule_at_called, false);

  sim_ctx.run(Time(2));
  BOOST_CHECK_EQUAL(sim_ctx.current_time().to_picoseconds(), 4U);
  BOOST_CHECK_EQUAL(schedule_in_void_called, true);
  BOOST_CHECK_EQUAL(schedule_in_time_called, true);
  BOOST_CHECK_EQUAL(schedule_at_called, false);

  sim_ctx.run_at(Time(6));
  BOOST_CHECK_EQUAL(schedule_at_called, true);
  BOOST_CHECK(sim_ctx.get_state() == Context::State::STOPPED);
}

BOOST_AUTO_TEST_CASE(ContextModuleAddRemoveAffectsInitializationLifecycle) {
  using Simo::Context;
  using Simo::Parameters;
  using Simo::Time;

  Context sim_ctx;
  Parameters module_params;
  module_params.name("tracked_module");

  InitTrackingModule kept_module;
  InitTrackingModule removed_module;

  sim_ctx.add(kept_module, module_params);
  sim_ctx.add(removed_module, module_params);
  sim_ctx.remove(removed_module);

  sim_ctx.run_at(Time::one);

  BOOST_CHECK_EQUAL(kept_module.was_initialized, true);
  BOOST_CHECK_EQUAL(removed_module.was_initialized, false);
  BOOST_CHECK_EQUAL(kept_module.initialize_calls, 1U);
  BOOST_CHECK_EQUAL(removed_module.initialize_calls, 0U);

  BOOST_CHECK_EQUAL(kept_module.name(), "tracked_module");
  BOOST_CHECK_EQUAL(&kept_module.sim_ctx(), &sim_ctx);
}

BOOST_AUTO_TEST_CASE(
    ContextInitializeReturnsFalseWhenModuleInitializationFails) {
  using Simo::Context;
  using Simo::Parameters;

  Context sim_ctx;
  Parameters module_params;
  FailingInitModule failing_module;

  sim_ctx.add(failing_module, module_params);

  BOOST_CHECK_EQUAL(sim_ctx.initialize().success(), false);
  BOOST_CHECK_EQUAL(failing_module.initialize_calls, 1U);
  BOOST_CHECK(sim_ctx.get_state() == Context::State::ERROR);
}

BOOST_AUTO_TEST_CASE(ContextSchedulesRepeatedFutureTickWhileRunning) {
  using Simo::Context;
  using Simo::Time;

  Context sim_ctx;
  std::size_t calls_at_five = 0;

  sim_ctx.schedule_at(Time::one, [&] {
    sim_ctx.schedule_at(Time(5), [&](const Time t) {
      BOOST_CHECK_EQUAL(t.to_picoseconds(), 5U);
      ++calls_at_five;
    });
    sim_ctx.schedule_at(Time(5), [&] { ++calls_at_five; });
  });

  sim_ctx.run_at(Time(6));

  BOOST_CHECK_EQUAL(calls_at_five, 2U);
}

BOOST_AUTO_TEST_CASE(ContextDispatchesPendingTickOnceAfterReinitialization) {
  Context sim_ctx;
  unsigned calls = 0;
  sim_ctx.schedule_at(Time::one, [&] { ++calls; });
  BOOST_REQUIRE(sim_ctx.initialize().success());
  BOOST_REQUIRE(sim_ctx.initialize().success());

  const auto result = sim_ctx.run_at(Time::one);
  BOOST_REQUIRE(result.has_value());
  BOOST_CHECK(*result == Context::RunStatus::STOPPED);
  BOOST_CHECK_EQUAL(calls, 1U);
}

BOOST_AUTO_TEST_CASE(ContextDispatchesWholeBatchWhileFutureTicksGrow) {
  Context sim_ctx;
  constexpr uint64_t last_tick = 257;
  std::vector<uint64_t> observed;
  const auto record = [&](Time t) { observed.push_back(t.to_picoseconds()); };
  sim_ctx.schedule_at(Time::one, [&] {
    for (uint64_t tick = last_tick; tick > 1; --tick) {
      sim_ctx.schedule_at(Time(tick), record);
    }
    observed.push_back(0);
  });
  sim_ctx.schedule_at(Time::one, record);

  sim_ctx.run_at(Time(last_tick));

  BOOST_REQUIRE_EQUAL(observed.size(), last_tick + 1);
  for (uint64_t i = 0; i <= last_tick; ++i) {
    BOOST_CHECK_EQUAL(observed[i], i);
  }
}

BOOST_AUTO_TEST_CASE(TimingWheelOrdersRolloverOverflowAndSameTickCallbacks) {
  Context ctx;
  std::vector<unsigned> trace;
  auto record = [&](uint64_t tick, unsigned id) {
    ctx.schedule_at(Time(tick), [&, tick, id](Time t) {
      BOOST_CHECK_EQUAL(t.to_picoseconds(), tick);
      trace.push_back(id);
    });
  };
  constexpr auto last = UINT64_MAX;
  record(last, 10);
  record(8192, 8);
  record(4097, 6);
  record(4096, 4);
  record(0, 0);
  ctx.schedule_at(Time(4095), [&](Time) {
    trace.push_back(3);
    record(4096, 5);
    record(4097, 7);
  });
  ctx.schedule_at(Time(last - 63), [&](Time) {
    trace.push_back(9);
    record(last, 11);
  });
  record(1, 1);
  record(64, 2);
  BOOST_REQUIRE(ctx.run_at(Time(4094)).has_value());
  BOOST_REQUIRE_EQUAL(trace.size(), 3U);
  BOOST_REQUIRE(ctx.run_at(Time(last)).has_value());
  BOOST_REQUIRE_EQUAL(trace.size(), 12U);
  for (unsigned i = 0; i < trace.size(); ++i) BOOST_CHECK_EQUAL(trace[i], i);
}

BOOST_AUTO_TEST_CASE(ContextReusesCallbackBatchesAcrossRuns) {
  Context sim_ctx;
  for (const unsigned count : {4U, 5U, 2U, 9U}) {
    std::vector<unsigned> order;
    auto capture = std::make_shared<int>(0);
    std::weak_ptr<int> lifetime = capture;
    const auto tick = sim_ctx.current_time() + Time::one;
    for (unsigned i = 0; i < count; ++i) {
      sim_ctx.schedule_at(tick, [&, capture, i](Time) {
        ++*capture;
        order.push_back(i);
      });
    }
    capture.reset();
    BOOST_REQUIRE(sim_ctx.run_at(tick).has_value());
    BOOST_CHECK(lifetime.expired());
    BOOST_REQUIRE_EQUAL(order.size(), count);
    for (unsigned i = 0; i < count; ++i) {
      BOOST_CHECK_EQUAL(order[i], i);
    }
  }
}

BOOST_AUTO_TEST_CASE(ContextReleasesCompletedAndPendingCallbackCaptures) {
  auto completed = std::make_shared<int>(0);
  auto pending = std::make_shared<int>(0);
  {
    Context sim_ctx;
    sim_ctx.schedule_at(Time(1), [completed](Time) { ++*completed; });
    sim_ctx.schedule_at(Time(2), [pending](Time) { ++*pending; });
    sim_ctx.run_at(Time(1));

    BOOST_CHECK_EQUAL(*completed, 1);
    BOOST_CHECK_EQUAL(completed.use_count(), 1);
    BOOST_CHECK_GT(pending.use_count(), 1);
  }
  BOOST_CHECK_EQUAL(*pending, 0);
  BOOST_CHECK_EQUAL(pending.use_count(), 1);
}

BOOST_AUTO_TEST_CASE(ContextSchedulesEarlierFutureTickWhileLaterTickQueued) {
  using Simo::Context;
  using Simo::Time;

  Context sim_ctx;
  std::vector<uint64_t> periodic_call_times;
  bool final_event_called = false;

  sim_ctx.schedule_at(Time(50), [&](const Time t) {
    BOOST_CHECK_EQUAL(t.to_picoseconds(), 50U);
    final_event_called = true;
  });

  std::function<void()> periodic_event;
  periodic_event = [&] {
    periodic_call_times.push_back(sim_ctx.current_time().to_picoseconds());
    if (periodic_call_times.size() < 5) {
      sim_ctx.schedule_in(Time(10), periodic_event);
    }
  };

  sim_ctx.schedule_at(Time::zero, periodic_event);
  sim_ctx.run_at(Time(50));

  BOOST_REQUIRE_EQUAL(periodic_call_times.size(), 5U);
  BOOST_CHECK_EQUAL(periodic_call_times[0], 0U);
  BOOST_CHECK_EQUAL(periodic_call_times[1], 10U);
  BOOST_CHECK_EQUAL(periodic_call_times[2], 20U);
  BOOST_CHECK_EQUAL(periodic_call_times[3], 30U);
  BOOST_CHECK_EQUAL(periodic_call_times[4], 40U);
  BOOST_CHECK_EQUAL(final_event_called, true);
}

BOOST_AUTO_TEST_CASE(ContextAddParameterTemplateInstantiations) {
  using Simo::Context;
  using Simo::Time;

  Context sim_ctx;
  sim_ctx.add_parameter<uint32_t>("u32", 11U);
  sim_ctx.add_parameter<double>("double", 3.5);
  sim_ctx.add_parameter<bool>("bool", true);
  sim_ctx.add_parameter<std::string>("string", "hello");
  sim_ctx.add_parameter<Time>("time", Time(12));

  sim_ctx.run_at(Time::one);
  BOOST_CHECK(sim_ctx.get_state() == Context::State::STOPPED);
}

BOOST_AUTO_TEST_CASE(ModuleParametersGetSubtreeHitAndMiss) {
  using Simo::Parameters;

  Parameters params;
  params.name("root");
  params.set<uint32_t>("cluster/width", 64);

  const auto subtree = params.get_subtree("cluster");
  BOOST_REQUIRE(subtree.has_value());
  BOOST_CHECK_EQUAL(subtree->name(), "cluster");
  auto* width = subtree->get<uint32_t>("width");
  BOOST_REQUIRE_NE(width, nullptr);
  BOOST_CHECK_EQUAL(width->value(), 64U);

  auto missing = params.get_subtree("missing");
  BOOST_CHECK_EQUAL(missing.has_value(), false);
}
}  // namespace Simo::Tests
