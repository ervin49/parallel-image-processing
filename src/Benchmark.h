#pragma once

#include <opencv2/core.hpp>
#include <opencv2/core/ocl.hpp>

#include <algorithm>
#include <chrono>
#include <vector>

struct BenchmarkResult
{
    double singleThreadedCpuMs = 0.0;
    double multiThreadedCpuMs = 0.0;
    // Upload to the GPU + the Operation on cv::UMat + download back to the CPU.
    double gpuMs = 0.0;
    bool gpuPathMeasured = false;
};

class Benchmark
{
public:
    // True when OpenCV can use OpenCL and its default OpenCL device is a GPU.
    // A CPU-only OpenCL driver (e.g. PoCL) does not count, so its timing is never shown as "GPU".
    static bool isGpuAvailable()
    {
        return cv::ocl::haveOpenCL() && cv::ocl::useOpenCL() &&
               (cv::ocl::Device::getDefault().type() & cv::ocl::Device::TYPE_GPU) != 0;
    }

    explicit Benchmark(const int repetitions = 5)
        : repetitions(std::max(1, repetitions))
    {
    }

    const BenchmarkResult& getLastResult() const
    {
        return lastResult;
    }

    void setLastResult(const BenchmarkResult& result)
    {
        lastResult = result;
    }

    const BenchmarkResult& getOriginalResult() const
    {
        return originalResult;
    }

    void setOriginalResult(const BenchmarkResult& result)
    {
        originalResult = result;
    }

    template <typename Operation>
    BenchmarkResult run(const cv::Mat& image, Operation operation)
    {
        cv::Mat output;
        return run(image, operation, output);
    }

    template <typename Operation>
    BenchmarkResult run(const cv::Mat& image, Operation operation, cv::Mat& output)
    {
        BenchmarkResult result;
        if (image.empty())
        {
            lastResult = result;
            return result;
        }

        const int originalThreadCount = cv::getNumThreads();

        cv::setNumThreads(1);
        cv::Mat singleThreadedOutput;
        result.singleThreadedCpuMs = measure([&]
        {
            operation(image, singleThreadedOutput);
        }, false);

        cv::setNumThreads(originalThreadCount);
        cv::Mat multiThreadedOutput;
        result.multiThreadedCpuMs = measure([&]
        {
            operation(image, multiThreadedOutput);
        }, false);
        multiThreadedOutput.copyTo(output);

        if (isGpuAvailable())
        {
            // End to end: include the transfer costs a real caller pays, not just the kernel.
            cv::UMat gpuImage;
            cv::UMat gpuOutput;
            cv::Mat downloadedOutput;

            result.gpuMs = measure([&]
            {
                image.copyTo(gpuImage);
                operation(gpuImage, gpuOutput);
                gpuOutput.copyTo(downloadedOutput);
            }, true);
            result.gpuPathMeasured = true;
        }

        lastResult = result;
        return result;
    }

private:
    int repetitions;
    BenchmarkResult lastResult;
    BenchmarkResult originalResult;

    template <typename Operation>
    double measure(Operation operation, const bool synchronizeOpenCL) const
    {
        using Clock = std::chrono::steady_clock;

        operation(); // Warm up the path; this excludes first-use setup from the samples.
        if (synchronizeOpenCL)
            cv::ocl::finish();

        std::vector<double> samples;
        samples.reserve(repetitions);
        for (int i = 0; i < repetitions; ++i)
        {
            if (synchronizeOpenCL)
                cv::ocl::finish();

            const auto start = Clock::now();
            operation();
            if (synchronizeOpenCL)
                cv::ocl::finish();
            const auto end = Clock::now();

            samples.push_back(std::chrono::duration<double, std::milli>(end - start).count());
        }

        std::ranges::sort(samples);
        return samples[samples.size() / 2];
    }
};
