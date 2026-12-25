// Small, single-threaded operations on two alternative in-memory UUID indexes.
// No application startup, network, SQL, JSON parsing or random generation is timed.
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <memory>
#include <numeric>
#include <random>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <vector>
#include <sched.h>
#include <sys/utsname.h>

namespace {
using Clock = std::chrono::steady_clock;
using Time = Clock::time_point;
constexpr std::size_t Width = 8;
constexpr std::size_t Batch = 256;
constexpr std::size_t SampleStride = 64;
constexpr std::array<std::size_t, 3> PhaseOps{2048, 8192, 256};
constexpr std::array<const char*, 3> PhaseNames{"warmup", "measurement", "teardown"};

std::int64_t ns(Time start, Time finish) {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(finish - start).count();
}

// The compiler barrier preserves the observed result. It has no hardware fence
// or syscall. Calling it once per batch also lets us measure harness overhead.
template <typename T> inline void observe(const T& value) {
    asm volatile("" : : "g"(value) : "memory");
}

struct PatientIndexValue {
    std::uint64_t revision;
    std::uint32_t flags;
};
using Ordered = std::map<std::string, PatientIndexValue>;
using Hashed = std::unordered_map<std::string, PatientIndexValue>;
using Operation = std::array<std::size_t, Width>;

enum class Scenario { Read, Update, Mixed };
const char* name(Scenario scenario) {
    switch (scenario) {
        case Scenario::Read: return "read";
        case Scenario::Update: return "update";
        case Scenario::Mixed: return "mixed";
    }
    throw std::logic_error("Unknown scenario");
}
bool writes(Scenario scenario, std::size_t globalOperation) {
    return scenario == Scenario::Update ||
        (scenario == Scenario::Mixed && globalOperation % 5 == 4);
}

std::uint64_t fingerprint(const std::vector<PatientIndexValue>& values) {
    std::uint64_t result = 0;
    for (std::size_t index = 0; index < values.size(); ++index)
        result += (index + 1) * (values[index].revision * 131 + values[index].flags);
    return result;
}

struct Workload {
    std::vector<std::string> keys;
    std::vector<PatientIndexValue> initial;
    std::vector<PatientIndexValue> expected;
    std::vector<Operation> schedule;
    std::vector<std::size_t> insertionOrder;
    std::array<std::uint64_t, 3> expectedWitness{};
};

Workload workload(std::size_t size, Scenario scenario, std::uint64_t seed) {
    Workload data;
    data.keys.reserve(size);
    data.initial.reserve(size);
    for (std::size_t index = 0; index < size; ++index) {
        char key[37];
        std::snprintf(key, sizeof(key), "%08x-%04x-4000-8000-%012llx",
                      static_cast<unsigned>(seed & 0xffffffff),
                      static_cast<unsigned>((seed >> 32) & 0xffff),
                      static_cast<unsigned long long>(index));
        data.keys.emplace_back(key);
        data.initial.push_back({index % 17, static_cast<std::uint32_t>((index * 13) % 1024)});
    }
    std::mt19937_64 random(seed);
    data.insertionOrder.resize(size);
    std::iota(data.insertionOrder.begin(), data.insertionOrder.end(), 0);
    std::shuffle(data.insertionOrder.begin(), data.insertionOrder.end(), random);
    const auto count = std::accumulate(PhaseOps.begin(), PhaseOps.end(), std::size_t{0});
    data.schedule.resize(count);
    for (auto& operation : data.schedule)
        for (auto& index : operation)
            index = static_cast<std::size_t>(random() % size);

    // Independent reference model: a flat vector indexed by the generated ID.
    // It neither calls either index implementation nor executes inside timing.
    data.expected = data.initial;
    std::size_t offset = 0;
    for (std::size_t phase = 0; phase < PhaseOps.size(); ++phase) {
        std::uint64_t witness = 0;
        for (std::size_t op = offset; op < offset + PhaseOps[phase]; ++op) {
            const bool update = scenario == Scenario::Update ||
                (scenario == Scenario::Mixed && (op + 1) % 5 == 0);
            for (const auto index : data.schedule[op]) {
                auto& value = data.expected[index];
                if (update) {
                    value.revision = value.revision + 1;
                    value.flags = value.flags ^ static_cast<std::uint32_t>((index & 255) + 69);
                }
                witness += value.revision * 131 + value.flags + index;
            }
        }
        data.expectedWitness[phase] = witness;
        offset += PhaseOps[phase];
    }
    return data;
}

struct MeasuredBatch {
    std::size_t index;
    std::int64_t started;
    std::int64_t elapsed;
    std::size_t operations;
};
struct LatencySample {
    std::size_t operationIndex;
    std::int64_t started;
    std::int64_t elapsed;
};
struct Phase {
    std::size_t operations = 0;
    std::size_t reads = 0;
    std::size_t updates = 0;
    std::int64_t elapsed = 0;
    std::int64_t wall = 0;
    std::uint64_t witness = 0;
};
struct Observation {
    std::string implementation;
    Scenario scenario;
    std::size_t size;
    std::size_t order;
    std::int64_t setup;
    std::int64_t destruction;
    std::int64_t wall;
    std::uint64_t checksum = 0;
    std::uint64_t expectedChecksum = 0;
    std::array<Phase, 3> phases;
    std::array<std::uint64_t, 3> expectedWitness{};
    std::vector<MeasuredBatch> batches;
    std::vector<LatencySample> latencySamples;
};

template <typename Index>
std::uint64_t execute(Index& index, const Workload& data, Scenario scenario,
                      std::size_t first, std::size_t count) {
    std::uint64_t witness = 0;
    for (std::size_t op = first; op < first + count; ++op) {
        const bool update = writes(scenario, op);
        for (const auto keyIndex : data.schedule[op]) {
            // Every key exists: identical lookup semantics, no allocation or
            // changing container size in the measured phases.
            auto found = index.find(data.keys[keyIndex]);
            auto& value = found->second;
            if (update) {
                ++value.revision;
                value.flags ^= static_cast<std::uint32_t>((keyIndex & 255) + 69);
            }
            witness += value.revision * 131 + value.flags + keyIndex;
        }
    }
    observe(witness);
    return witness;
}

template <typename Index>
Observation measure(const Workload& data, Scenario scenario, const char* implementation,
                    std::size_t order, Time trialStart) {
    Observation result{};
    result.implementation = implementation;
    result.scenario = scenario;
    result.size = data.keys.size();
    result.order = order;
    result.batches.reserve(PhaseOps[1] / Batch);
    result.latencySamples.reserve(PhaseOps[1] / SampleStride);
    result.expectedWitness = data.expectedWitness;
    const auto observationStart = Clock::now();
    const auto setupStart = Clock::now();
    auto index = std::make_unique<Index>();
    if constexpr (std::is_same_v<Index, Hashed>) {
        index->max_load_factor(0.7f);
        index->reserve(data.keys.size());
    }
    for (const auto i : data.insertionOrder)
        index->emplace(data.keys[i], data.initial[i]);
    result.setup = ns(setupStart, Clock::now());
    std::size_t offset = 0;
    for (std::size_t phase = 0; phase < PhaseOps.size(); ++phase) {
        auto& stats = result.phases[phase];
        stats.operations = PhaseOps[phase];
        for (std::size_t op = offset; op < offset + stats.operations; ++op) {
            if (writes(scenario, op)) stats.updates += Width;
            else stats.reads += Width;
        }
        const auto phaseStart = Clock::now();
        for (std::size_t first = offset; first < offset + stats.operations; first += Batch) {
            const auto count = std::min(Batch, offset + stats.operations - first);
            std::array<LatencySample, Batch / SampleStride> samples{};
            std::size_t sampleCount = 0;
            std::uint64_t witness = 0;
            const auto start = Clock::now();
            if (phase == 1) {
                for (std::size_t chunk = first; chunk < first + count; chunk += SampleStride) {
                    const auto sampleStart = Clock::now();
                    witness += execute(*index, data, scenario, chunk, 1);
                    const auto sampleFinish = Clock::now();
                    samples[sampleCount++] = {chunk - offset, ns(trialStart, sampleStart), ns(sampleStart, sampleFinish)};
                    const auto remaining = std::min(SampleStride, first + count - chunk) - 1;
                    witness += execute(*index, data, scenario, chunk + 1, remaining);
                }
            } else {
                witness = execute(*index, data, scenario, first, count);
            }
            const auto finish = Clock::now();
            stats.elapsed += ns(start, finish);
            stats.witness += witness;
            if (phase == 1) {
                result.batches.push_back({result.batches.size(), ns(trialStart, start), ns(start, finish), count});
                result.latencySamples.insert(result.latencySamples.end(), samples.begin(), samples.begin() + sampleCount);
            }
        }
        stats.wall = ns(phaseStart, Clock::now());
        if (stats.witness != data.expectedWitness[phase])
            throw std::runtime_error("Observed witness differs from independent reference model");
        offset += stats.operations;
    }
    std::vector<PatientIndexValue> actual;
    actual.reserve(data.keys.size());
    for (std::size_t i = 0; i < data.keys.size(); ++i) {
        const auto& value = index->at(data.keys[i]);
        const auto& expected = data.expected[i];
        if (value.revision != expected.revision || value.flags != expected.flags)
            throw std::runtime_error("Final index state differs from independent reference model");
        actual.push_back(value);
    }
    result.checksum = fingerprint(actual);
    result.expectedChecksum = fingerprint(data.expected);
    const auto destructionStart = Clock::now();
    index.reset();
    result.destruction = ns(destructionStart, Clock::now());
    result.wall = ns(observationStart, Clock::now());
    return result;
}

double median(std::vector<double> values) {
    std::sort(values.begin(), values.end());
    const auto middle = values.size() / 2;
    return values.size() % 2 ? values[middle] : (values[middle - 1] + values[middle]) / 2;
}
struct Overhead {
    std::vector<double> samples;
    double timerPairMedian;
    double timerPairMean;
    double timerMinPositive;
    std::vector<double> timerSamples;
};
Overhead overhead() {
    Overhead result;
    // Same batching and sparse timer pattern; the index workload is replaced
    // with empty per-operation compiler barriers.
    // It is deliberately measured, not hard-coded or subtracted from results.
    const auto emptyBatch = []() {
        std::array<LatencySample, Batch / SampleStride> samples{};
        const auto start = Clock::now();
        for (std::size_t chunk = 0; chunk < Batch; chunk += SampleStride) {
            const auto sampleStart = Clock::now();
            observe(chunk);
            const auto sampleFinish = Clock::now();
            samples[chunk / SampleStride] = {chunk, ns(start, sampleStart), ns(sampleStart, sampleFinish)};
            for (std::size_t op = chunk + 1; op < chunk + SampleStride; ++op) observe(op);
        }
        const auto finish = Clock::now();
        observe(samples);
        return ns(start, finish);
    };
    for (int warmup = 0; warmup < 100; ++warmup) observe(emptyBatch());
    for (int sample = 0; sample < 100; ++sample) {
        result.samples.push_back(static_cast<double>(emptyBatch()) / Batch);
    }
    std::vector<double> timer;
    for (int sample = 0; sample < 100; ++sample) {
        const auto start = Clock::now();
        const auto finish = Clock::now();
        timer.push_back(static_cast<double>(ns(start, finish)));
    }
    result.timerPairMedian = median(timer);
    result.timerPairMean = std::accumulate(timer.begin(), timer.end(), 0.0) / timer.size();
    result.timerMinPositive = 0;
    for (const auto elapsed : timer)
        if (elapsed > 0 && (result.timerMinPositive == 0 || elapsed < result.timerMinPositive))
            result.timerMinPositive = elapsed;
    result.timerSamples = std::move(timer);
    return result;
}

void writeObservation(std::ostream& output, const Observation& result) {
    output << "{\"implementation\":\"" << result.implementation
        << "\",\"scenario\":\"" << name(result.scenario) << "\",\"size\":" << result.size
        << ",\"order_index\":" << result.order << ",\"setup_ns\":" << result.setup
        << ",\"destruction_ns\":" << result.destruction << ",\"wall_time_ns\":" << result.wall
        << ",\"checksum\":" << result.checksum << ",\"expected_checksum\":" << result.expectedChecksum
        << ",\"correct\":true,\"phases\":{";
    for (std::size_t phase = 0; phase < PhaseOps.size(); ++phase) {
        if (phase) output << ',';
        const auto& stats = result.phases[phase];
        output << '"' << PhaseNames[phase] << "\":{\"operations\":" << stats.operations
            << ",\"key_accesses\":" << stats.operations * Width
            << ",\"read_accesses\":" << stats.reads << ",\"write_accesses\":" << stats.updates
            << ",\"elapsed_ns\":" << stats.elapsed << ",\"wall_time_ns\":" << stats.wall
            << ",\"witness\":" << stats.witness << ",\"expected_witness\":" << result.expectedWitness[phase] << '}';
    }
    output << "},\"batches\":[";
    for (std::size_t i = 0; i < result.batches.size(); ++i) {
        if (i) output << ',';
        const auto& batch = result.batches[i];
        output << "{\"index\":" << batch.index << ",\"started_ns\":" << batch.started
            << ",\"elapsed_ns\":" << batch.elapsed << ",\"operations\":" << batch.operations
            << ",\"ns_per_op\":" << static_cast<double>(batch.elapsed) / batch.operations << '}';
    }
    output << "],\"latency_samples\":[";
    for (std::size_t i = 0; i < result.latencySamples.size(); ++i) {
        if (i) output << ',';
        const auto& sample = result.latencySamples[i];
        output << "{\"operation_index\":" << sample.operationIndex << ",\"started_ns\":" << sample.started
            << ",\"elapsed_ns\":" << sample.elapsed << '}';
    }
    output << "]}";
}

struct Arguments {
    std::uint64_t trial = 0;
    std::uint64_t seed = 2026;
    std::string output;
    bool selfTest = false;
};
Arguments arguments(int argc, char** argv) {
    Arguments result;
    for (int i = 1; i < argc; ++i) {
        const std::string option = argv[i];
        if (option == "--self-test") { result.selfTest = true; continue; }
        if (option != "--trial" && option != "--seed" && option != "--output")
            throw std::runtime_error("Usage: index_bench --trial N --seed N --output FILE | --self-test");
        if (++i == argc) throw std::runtime_error("Missing value for " + option);
        if (option == "--output") result.output = argv[i];
        else {
            const std::string value = argv[i];
            if (value.empty() || value.find_first_not_of("0123456789") != std::string::npos)
                throw std::runtime_error("Expected unsigned integer for " + option);
            const auto number = std::stoull(value);
            if (option == "--trial") result.trial = number;
            else result.seed = number;
        }
    }
    if (!result.selfTest && result.output.empty()) throw std::runtime_error("--output is required");
    return result;
}

void jsonString(std::ostream& output, const std::string& value) {
    output << '"';
    for (const auto character : value) {
        if (character == '"' || character == '\\') output << '\\';
        if (static_cast<unsigned char>(character) < 32)
            throw std::runtime_error("Unexpected control character in system metadata");
        output << character;
    }
    output << '"';
}

struct Machine {
    std::vector<int> affinity;
    int cpu;
    std::string kernel;
    std::string architecture;
};
Machine machine() {
    cpu_set_t allowed;
    if (sched_getaffinity(0, sizeof(allowed), &allowed) != 0)
        throw std::runtime_error("Cannot read CPU affinity");
    Machine result;
    for (int cpu = 0; cpu < CPU_SETSIZE; ++cpu)
        if (CPU_ISSET(cpu, &allowed)) result.affinity.push_back(cpu);
    if (result.affinity.size() != 1)
        throw std::runtime_error("Benchmark requires exactly one CPU: use Docker --cpuset-cpus or taskset");
    result.cpu = sched_getcpu();
    struct utsname system {};
    if (uname(&system) != 0) throw std::runtime_error("Cannot read uname metadata");
    result.kernel = std::string(system.sysname) + " " + system.release;
    result.architecture = system.machine;
    return result;
}

void selfTest() {
    for (const auto scenario : {Scenario::Read, Scenario::Update, Scenario::Mixed}) {
        auto data = workload(16, scenario, 2026);
        const auto ordered = measure<Ordered>(data, scenario, "map", 0, Clock::now());
        const auto hashed = measure<Hashed>(data, scenario, "unordered_map", 1, Clock::now());
        if (ordered.checksum != hashed.checksum) throw std::runtime_error("Index checksums differ");
        if (ordered.latencySamples.size() != PhaseOps[1] / SampleStride)
            throw std::runtime_error("Incorrect individual latency sample count");
        for (std::size_t i = 0; i < ordered.latencySamples.size(); ++i)
            if (ordered.latencySamples[i].operationIndex != i * SampleStride || ordered.latencySamples[i].elapsed <= 0)
                throw std::runtime_error("Invalid individual latency sample");
        for (std::size_t phase = 0; phase < PhaseOps.size(); ++phase) {
            const auto& stats = ordered.phases[phase];
            if (stats.reads + stats.updates != PhaseOps[phase] * Width)
                throw std::runtime_error("Incorrect access accounting");
        }
        // Validate that an intentionally altered oracle is rejected.
        data.expectedWitness[0] += 1;
        bool rejected = false;
        try { measure<Ordered>(data, scenario, "map", 0, Clock::now()); }
        catch (const std::runtime_error&) { rejected = true; }
        if (!rejected) throw std::runtime_error("Reference mismatch was accepted");
    }
    std::cout << "PASS: independent oracle, both indexes, all scenarios, counters and mismatch detection\n";
}
}  // namespace

int main(int argc, char** argv) {
    try {
        const auto args = arguments(argc, argv);
        if (args.selfTest) { selfTest(); return 0; }
        const auto system = machine();
        const auto trialStart = Clock::now();
        const auto cpuStart = std::clock();
        const auto harness = overhead();
        std::vector<Observation> observations;
        constexpr std::array<std::size_t, 4> Sizes{1024, 16384, 50000, 100000};
        for (std::size_t sizeIndex = 0; sizeIndex < Sizes.size(); ++sizeIndex) {
            const auto size = Sizes[sizeIndex];
            for (std::size_t scenarioIndex = 0; scenarioIndex < 3; ++scenarioIndex) {
                const auto scenario = static_cast<Scenario>(scenarioIndex);
                const auto seed = args.seed + args.trial * 1009 + sizeIndex * 101 + scenarioIndex * 17;
                const auto data = workload(size, scenario, seed);
                const bool hashedFirst = (args.trial + scenarioIndex + sizeIndex) % 2 != 0;
                for (std::size_t position = 0; position < 2; ++position) {
                    const bool hashed = (position == 0) == hashedFirst;
                    if (hashed) observations.push_back(measure<Hashed>(data, scenario, "unordered_map", observations.size(), trialStart));
                    else observations.push_back(measure<Ordered>(data, scenario, "map", observations.size(), trialStart));
                }
            }
        }
        const auto wall = ns(trialStart, Clock::now());
        const auto cpu = static_cast<std::int64_t>((std::clock() - cpuStart) * (1000000000.0 / CLOCKS_PER_SEC));
        const auto cpuFinished = sched_getcpu();
        if (cpuFinished != system.cpu) throw std::runtime_error("Benchmark migrated between CPUs");
        std::ofstream file(args.output, std::ios::out | std::ios::trunc);
        if (!file) throw std::runtime_error("Cannot open output: " + args.output);
        file << std::setprecision(12) << "{\"schema_version\":1,\"trial\":" << args.trial
            << ",\"seed\":" << args.seed << ",\"logical_width\":" << Width
            << ",\"phase_operations\":{\"warmup\":2048,\"measurement\":8192,\"teardown\":256}"
            << ",\"batch_operations\":" << Batch << ",\"wall_time_ns\":" << wall
            << ",\"latency_sample_stride\":" << SampleStride
            << ",\"cpu_time_ns\":" << cpu << ",\"machine\":{\"compiler\":";
        jsonString(file, __VERSION__);
        file << ",\"kernel\":";
        jsonString(file, system.kernel);
        file << ",\"architecture\":";
        jsonString(file, system.architecture);
        file << ",\"affinity_cpus\":[" << system.affinity[0] << "],\"cpu_started\":" << system.cpu
            << ",\"cpu_finished\":" << cpuFinished << "},\"clock\":{\"name\":\"steady_clock\",\"is_steady\":"
            << (Clock::is_steady ? "true" : "false") << "},\"overhead\":{\"batch_operations\":" << Batch
            << ",\"min_ns_per_op\":" << *std::min_element(harness.samples.begin(), harness.samples.end())
            << ",\"median_ns_per_op\":" << median(harness.samples)
            << ",\"warmup_empty_iterations\":" << 100 * Batch << ",\"measurement_empty_iterations\":" << 100 * Batch
            << ",\"latency_sample_stride\":" << SampleStride
            << ",\"timer_pair_ns_median\":" << harness.timerPairMedian
            << ",\"timer_pair_ns_mean\":" << harness.timerPairMean
            << ",\"timer_min_positive_delta_ns\":" << harness.timerMinPositive
            << ",\"timer_pair_samples_ns\":[";
        for (std::size_t i = 0; i < harness.timerSamples.size(); ++i) {
            if (i) file << ',';
            file << harness.timerSamples[i];
        }
        file << "],\"samples_ns_per_op\":[";
        for (std::size_t i = 0; i < harness.samples.size(); ++i) {
            if (i) file << ',';
            file << harness.samples[i];
        }
        file << "]},\"observations\":[";
        for (std::size_t i = 0; i < observations.size(); ++i) {
            if (i) file << ',';
            writeObservation(file, observations[i]);
        }
        file << "]}\n";
        if (!file) throw std::runtime_error("Could not write complete output");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Benchmark failed: " << error.what() << '\n';
        return 1;
    }
}
