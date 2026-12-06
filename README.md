# Parallel Image Processing

A desktop image editor built for a bachelor's thesis. It applies filters and color adjustments to images and measures how long each operation takes on three execution paths:

- **Single-threaded CPU**
- **Multi-threaded CPU**
- **GPU**, through OpenCL

The question behind the project is how these paths compare across different kinds of image operations, and when the GPU is worth the overhead.

<!-- Add a screenshot of the editor here, for example: ![Editor](docs/screenshot.png) -->

## Features

- **Filters:** Grayscale, Gaussian Blur, Median Blur, Sharpening, and a reset to the original image.
- **Adjustments:** Brightness, Contrast, Saturation, Warmth and Invert Colors. Adjustments are always recomputed from the current base image, so moving a slider never stacks on top of its previous value.
- **Benchmarking:** every filter, and every change to an adjustment, runs on all three paths, and then the timings are shown.
- **Files:** open and save PNG, JPEG, BMP and TIFF images through native file dialogs (Open, Save, Save As).

## Requirements

Tested on Linux and Windows.

- CMake 3.20+
- A C++23 compiler (GCC or Clang)
- OpenCV 4
- GLFW 3 and OpenGL
- **Linux only:** GTK 3 and Wayland development files, used by the native file dialogs
- **Optional:** an OpenCL driver for your GPU. Without one the app still works, but the GPU timing is not shown.

Dear ImGui and Native File Dialog Extended are included in `external/`, so you don't need to install them.

## Building and running

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
./build/parallel_image_processing
```

## Running the tests

```sh
cmake -S . -B build -G Ninja -DBUILD_TESTING=ON
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

The unit tests check the filters and adjustments, compare CPU (`cv::Mat`) and GPU (`cv::UMat`) results for equality, and check that images survive a save and load round trip. GitHub Actions runs them on every push and pull request.

## How the benchmark works

Each filter or adjustment is timed on three paths:

| Path | How it runs |
|---|---|
| Single-threaded CPU | OpenCV limited to one thread with `cv::setNumThreads(1)` |
| Multi-threaded CPU | OpenCV with its default thread count |
| GPU | The same operation on a `cv::UMat`, which OpenCV dispatches to OpenCL |

For each path the operation runs once as a warm-up, so first-use setup costs are left out, and then 5 more times. The reported time is the **median** of those 5 runs, which is less sensitive to outliers than the mean. On the GPU path, `cv::ocl::finish()` is called before and after each run so the timer measures the finished work, not just the moment it was queued. The image is copied to the GPU before timing starts, so the GPU figure does not include that upload.

## Project structure

| File | Responsibility |
|---|---|
| `main.cpp` | Sets up the window, OpenGL and Dear ImGui, and runs the main loop |
| `src/EditableImage` | Holds the current, original and base images; loads and saves files |
| `src/ImageProcessor` | The filters and adjustments, for both `cv::Mat` and `cv::UMat` |
| `src/Benchmark.h` | Times an operation on the single-threaded, multi-threaded and GPU paths |
| `src/ImageEditorUI` | Draws the menu bar, sidebar, image view and benchmark results |
| `src/EditorUiState.h` | Slider values and other UI state |
| `src/TextureUploader` | Uploads an image to an OpenGL texture for display |
| `tests/ImageUnitTests.cpp` | Unit tests |

## Bibliography

1. Gonzalez, R. C., & Woods, R. E. (2018). *Digital Image Processing* (4th ed.). Pearson. [Publisher page](https://www.pearson.com/en-us/subject-catalog/p/digital-image-processing/P200000003224/9780133356748).
2. Szeliski, R. (2022). *Computer Vision: Algorithms and Applications* (2nd ed.). Springer. https://doi.org/10.1007/978-3-030-34372-9.
3. Hwu, W.-M. W., Kirk, D. B., & El Hajj, I. (2022). *Programming Massively Parallel Processors: A Hands-on Approach* (4th ed.). Morgan Kaufmann. [Publisher page](https://www.educate.elsevier.com/book/details/9780323912310).
4. Bradski, G., & Kaehler, A. (2008). *Learning OpenCV: Computer Vision with the OpenCV Library*. O'Reilly Media. [OpenCV book page](https://opencv.org/book/learning-opencv/).
5. Munshi, A., Gaster, B. R., Mattson, T. G., & Ginsburg, D. (2011). *OpenCL Programming Guide*. Addison-Wesley Professional.
