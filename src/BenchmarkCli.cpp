#include "BenchmarkCli.h"

#include <clocale>
#include <fstream>
#include <iostream>
#include <random>
#include <string>
#include <utility>
#include <vector>

#include <opencv2/core.hpp>

#include "Benchmark.h"
#include "ImageProcessor.h"

namespace
{
struct Options
{
    std::string outputPath = "benchmark_results.csv";
    int repetitions = 5;
    bool help = false;
};

void printUsage(std::ostream& stream, const char* program)
{
    stream << "Usage: " << program << " --benchmark [--output PATH | --path PATH] [--repetitions N] [--help]\n"
           << "\n"
           << "Runs every filter/adjustment at several image sizes on the single-threaded\n"
           << "CPU, multi-threaded CPU and GPU (OpenCL) paths and writes the timings as CSV.\n"
           << "With no arguments the GUI editor starts instead.\n"
           << "\n"
           << "Options:\n"
           << "  --output PATH     CSV file to write (default: benchmark_results.csv)\n"
           << "  --path PATH       Alias for --output\n"
           << "  --repetitions N   timed repetitions per path, median reported (default: 5)\n"
           << "  --help            show this help\n";
}

bool parseOptions(int argc, char** argv, Options& options)
{
    // argv[1] is "--benchmark" (consumed by the dispatch in main); parse the rest.
    for (int i = 2; i < argc; ++i)
    {
        const std::string argument = argv[i];
        if (argument == "--help" || argument == "-h")
        {
            options.help = true;
        }
        else if (argument == "--output" || argument == "--path")
        {
            if (i + 1 >= argc)
            {
                std::cerr << argument << " requires a path.\n";
                return false;
            }
            options.outputPath = argv[++i];
        }
        else if (argument == "--repetitions")
        {
            if (i + 1 >= argc)
            {
                std::cerr << "--repetitions requires a number.\n";
                return false;
            }
            try
            {
                std::size_t consumed = 0;
                const int value = std::stoi(argv[++i], &consumed);
                if (consumed == 0 || argv[i][consumed] != '\0' || value < 1)
                    throw std::invalid_argument("not a positive integer");
                options.repetitions = value;
            }
            catch (const std::exception&)
            {
                std::cerr << "--repetitions requires a positive integer.\n";
                return false;
            }
        }
        else
        {
            std::cerr << "Unknown argument: " << argument << '\n';
            return false;
        }
    }
    return true;
}

// Deterministic pseudo-random image, so runs are comparable across machines and executions.
cv::Mat makeTestImage(const int width, const int height)
{
    cv::Mat image(height, width, CV_8UC3);
    std::mt19937 rng(12345);
    std::uniform_int_distribution<int> distribution(0, 255);
    const std::size_t byteCount = image.total() * static_cast<std::size_t>(image.channels());
    for (std::size_t i = 0; i < byteCount; ++i)
        image.data[i] = static_cast<unsigned char>(distribution(rng));
    return image;
}
} // namespace

int runBenchmarkCli(int argc, char** argv)
{
    // Before any OpenCL use, so kernel constants are not formatted with commas.
    std::setlocale(LC_NUMERIC, "C");

    Options options;
    if (!parseOptions(argc, argv, options))
    {
        printUsage(std::cerr, argv[0]);
        return 2;
    }
    if (options.help)
    {
        printUsage(std::cout, argv[0]);
        return 0;
    }

    if (!Benchmark::isGpuAvailable())
        std::cerr << "No OpenCL GPU available; GPU timings will be empty.\n";

    std::ofstream output(options.outputPath);
    if (!output)
    {
        std::cerr << "Failed to open output file: " << options.outputPath << '\n';
        return 1;
    }
    output << "operation,width,height,channels,cpu_1t_ms,cpu_mt_ms,gpu_e2e_ms,gpu_e2e_speedup_vs_1t,gpu_e2e_speedup_vs_mt,brightness,contrast,saturation,warmth,invert\n";

    const ImageProcessor processor;
    Benchmark benchmark(options.repetitions);
    const std::vector<std::pair<int, int>> sizes = {
        {640, 480}, {1280, 720}, {1920, 1080}, {3840, 2160}};

    for (const auto& [width, height] : sizes)
    {
        const cv::Mat image = makeTestImage(width, height);

        // The fixed adjustment values recorded in the CSV columns for the combined pipeline.
        constexpr int adjustmentBrightness = 10;
        constexpr int adjustmentContrast = 20;
        constexpr int adjustmentSaturation = 30;
        constexpr int adjustmentWarmth = 10;
        constexpr bool adjustmentInvert = true;

        // Local generic lambda: one copy of the row-writing code for every operation,
        // instantiated for cv::Mat and cv::UMat by Benchmark::run. Adjustment columns
        // default to 0 for the filters, which apply no adjustments.
        auto benchmarkAndWrite = [&](const char* name, auto operation, const int brightness = 0,
                                     const int contrast = 0, const int saturation = 0, const int warmth = 0,
                                     const bool invertColors = false)
        {
            cv::Mat resultImage;
            const BenchmarkResult result = benchmark.run(image, operation, resultImage);
            output << name << ',' << image.cols << ',' << image.rows << ',' << image.channels() << ','
                   << result.singleThreadedCpuMs << ',' << result.multiThreadedCpuMs << ',';
            if (result.gpuPathMeasured)
                output << result.gpuMs;
            output << ',';
            if (result.gpuPathMeasured && result.gpuMs > 0.0)
                output << result.singleThreadedCpuMs / result.gpuMs;
            output << ',';
            if (result.gpuPathMeasured && result.gpuMs > 0.0)
                output << result.multiThreadedCpuMs / result.gpuMs;
            output << ',' << brightness << ',' << contrast << ',' << saturation << ',' << warmth << ','
                   << (invertColors ? 1 : 0) << '\n';
        };

        benchmarkAndWrite("Grayscale", [&](auto& source, auto& destination)
        {
            processor.toGrayscale(source, destination);
        });
        benchmarkAndWrite("GaussianBlur", [&](auto& source, auto& destination)
        {
            processor.gaussianBlur(source, destination);
        });
        benchmarkAndWrite("MedianBlur", [&](auto& source, auto& destination)
        {
            processor.medianBlur(source, destination);
        });
        benchmarkAndWrite("Sharpen", [&](auto& source, auto& destination)
        {
            processor.sharpen(source, destination);
        });
        benchmarkAndWrite("Adjustments", [&](auto& source, auto& destination)
        {
            processor.applyAdjustments(source, destination, adjustmentBrightness, adjustmentContrast,
                                       adjustmentSaturation, adjustmentWarmth, adjustmentInvert);
        }, adjustmentBrightness, adjustmentContrast, adjustmentSaturation, adjustmentWarmth, adjustmentInvert);
    }

    output.flush();
    if (!output)
    {
        std::cerr << "Failed to write output file: " << options.outputPath << '\n';
        return 1;
    }

    std::cerr << "Benchmark results written to " << options.outputPath << '\n';
    return 0;
}
