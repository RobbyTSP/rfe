#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <numeric>
#include <string>
#include <vector>

namespace rfe {

// ============================================================================
// RFE Beta 0.9.6: Automated Performance & Frame-Pacing Benchmark Recorder
//   - Computes Min / Avg / Max / 1%-Low / 0.1%-Low FPS & CPU/GPU percentiles
//   - Exports structured benchmark reports for regression tracking
// ============================================================================
struct BenchmarkSummary {
    uint32_t sampleCount = 0;
    double avgCpuMs = 0.0;
    double minCpuMs = 0.0;
    double maxCpuMs = 0.0;
    double p95CpuMs = 0.0;
    double p99CpuMs = 0.0;
    double p999CpuMs = 0.0;

    double avgFps = 0.0;
    double minFps = 0.0;
    double maxFps = 0.0;
    double onePercentLowFps = 0.0;
    double pointOnePercentLowFps = 0.0;

    double avgGpuMs = 0.0;
    double minGpuMs = 0.0;
    double maxGpuMs = 0.0;
    bool gpuTimingsValid = false;
};

class BenchmarkRecorder {
public:
    void reset(uint32_t reserveFrames = 256) {
        cpuMs_.clear();
        gpuMs_.clear();
        cpuMs_.reserve(reserveFrames);
        gpuMs_.reserve(reserveFrames);
    }

    void pushFrame(double cpuFrameMs, double gpuFrameMs = -1.0) {
        if (std::isfinite(cpuFrameMs) && cpuFrameMs > 0.0) {
            cpuMs_.push_back(cpuFrameMs);
        }
        if (std::isfinite(gpuFrameMs) && gpuFrameMs >= 0.0) {
            gpuMs_.push_back(gpuFrameMs);
        }
    }

    uint32_t count() const { return static_cast<uint32_t>(cpuMs_.size()); }

    BenchmarkSummary summarize() const {
        BenchmarkSummary s{};
        if (cpuMs_.empty()) return s;

        s.sampleCount = static_cast<uint32_t>(cpuMs_.size());
        std::vector<double> sorted = cpuMs_;
        std::sort(sorted.begin(), sorted.end());

        const double sum = std::accumulate(sorted.begin(), sorted.end(), 0.0);
        s.avgCpuMs = sum / static_cast<double>(sorted.size());
        s.minCpuMs = sorted.front();
        s.maxCpuMs = sorted.back();

        auto pct = [&](double q) -> double {
            const double idx = std::clamp(q, 0.0, 1.0) * static_cast<double>(sorted.size() - 1);
            const size_t lo = static_cast<size_t>(std::floor(idx));
            const size_t hi = static_cast<size_t>(std::ceil(idx));
            const double t = idx - static_cast<double>(lo);
            return sorted[lo] * (1.0 - t) + sorted[hi] * t;
        };

        s.p95CpuMs  = pct(0.95);
        s.p99CpuMs  = pct(0.99);
        s.p999CpuMs = pct(0.999);

        // Industry-standard 1%-low & 0.1%-low FPS: mean of the slowest 1% / 0.1% frames
        auto slowTailAvgMs = [&](double fraction) -> double {
            const size_t tailN = std::max<size_t>(1, static_cast<size_t>(std::ceil(static_cast<double>(sorted.size()) * fraction)));
            double tailSum = 0.0;
            for (size_t i = sorted.size() - tailN; i < sorted.size(); ++i) {
                tailSum += sorted[i];
            }
            return tailSum / static_cast<double>(tailN);
        };

        s.avgFps                = 1000.0 / std::max(0.001, s.avgCpuMs);
        s.maxFps                = 1000.0 / std::max(0.001, s.minCpuMs);
        s.minFps                = 1000.0 / std::max(0.001, s.maxCpuMs);
        s.onePercentLowFps      = 1000.0 / std::max(0.001, slowTailAvgMs(0.01));
        s.pointOnePercentLowFps = 1000.0 / std::max(0.001, slowTailAvgMs(0.001));

        if (!gpuMs_.empty()) {
            double gSum = 0.0;
            double gMin = gpuMs_[0];
            double gMax = gpuMs_[0];
            for (double v : gpuMs_) {
                gSum += v;
                if (v < gMin) gMin = v;
                if (v > gMax) gMax = v;
            }
            s.avgGpuMs = gSum / static_cast<double>(gpuMs_.size());
            s.minGpuMs = gMin;
            s.maxGpuMs = gMax;
            s.gpuTimingsValid = true;
        }
        return s;
    }

    static std::string formatReport(const std::string& label, const BenchmarkSummary& s) {
        char buf[768];
        std::snprintf(
            buf, sizeof(buf),
            "=== RFE BENCHMARK REPORT: %s (%u frames) ===\n"
            "  FPS : Avg %7.1f | Min %7.1f | Max %7.1f | 1%%-Low %7.1f | 0.1%%-Low %7.1f\n"
            "  CPU : Avg %6.2fms | Min %6.2fms | P95 %6.2fms | P99 %6.2fms | Max %6.2fms\n"
            "  GPU : %s (Avg %6.2fms | Min %6.2fms | Max %6.2fms)\n",
            label.c_str(), s.sampleCount,
            s.avgFps, s.minFps, s.maxFps, s.onePercentLowFps, s.pointOnePercentLowFps,
            s.avgCpuMs, s.minCpuMs, s.p95CpuMs, s.p99CpuMs, s.maxCpuMs,
            s.gpuTimingsValid ? "HW-TIMESTAMPS" : "N/A",
            s.avgGpuMs, s.minGpuMs, s.maxGpuMs
        );
        return std::string(buf);
    }

    static bool writeReport(const std::string& path, const std::string& label, const BenchmarkSummary& s) {
        std::ofstream out(path);
        if (!out.is_open()) return false;
        out << formatReport(label, s);
        return out.good();
    }

private:
    std::vector<double> cpuMs_;
    std::vector<double> gpuMs_;
};

} // namespace rfe
