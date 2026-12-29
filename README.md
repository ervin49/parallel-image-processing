# Parallel Image Processing

I built this desktop image editor for my bachelor's thesis. You can apply filters and color adjustments to an image, and every time you do, the app times the operation three ways:

- on one CPU thread
- on all CPU threads
- on the GPU, through OpenCL

The thesis looks at how these three compare for different kinds of image operations, and at when the GPU is actually worth the cost of using it.

<!-- Add a screenshot of the editor here, for example: ![Editor](docs/screenshot.png) -->

## Features

- Filters: Grayscale, Gaussian Blur, Median Blur and Sharpening. "Original" undoes everything and takes you back to the loaded image.
- Adjustments: Brightness, Contrast, Saturation, Warmth and Invert Colors. These are recomputed from the base image each time, so dragging a slider back and forth doesn't pile the effect up.
- Timings: every filter, and every change to an adjustment, runs on all three paths. The sidebar panel under the controls shows the operation, the image size, a time and a bar for each path (the fastest one is highlighted), and how much faster the GPU was. Without OpenCL the GPU row just says "n/a".
- Files: PNG, JPEG, BMP and TIFF, opened and saved through your system's own file dialogs.

## Requirements

I've tested it on Linux and Windows. You'll need:

- CMake 3.20 or newer
- a C++23 compiler (GCC or Clang)
- OpenCV 5
- GLFW 3 and OpenGL
- on Linux, the GTK 3 and Wayland development packages (the file dialogs use them)
- optionally, an OpenCL driver for your GPU. The app runs fine without one; you just won't get GPU timings.

Dear ImGui and Native File Dialog Extended are already in `external/`.

## Building and running

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
./build/parallel_image_processing
```

### Headless benchmark (`--benchmark`)

With `--benchmark` as the first argument, the app runs every filter and adjustment at several image sizes on the single-threaded CPU, multi-threaded CPU and GPU (OpenCL) paths and writes the timings to a CSV file instead of opening the editor. With no arguments the GUI editor starts instead.

```sh
./build/parallel_image_processing --benchmark --path results.csv --repetitions 20
./build/parallel_image_processing --benchmark --output results.csv --repetitions 5
./build/parallel_image_processing --benchmark --help
```

| Option | Description |
|---|---|
| `--benchmark` | Run the headless benchmark. Must be the first argument. |
| `--path PATH`, `--output PATH` | CSV file to write the results to. `--path` is an alias for `--output`. Default: `benchmark_results.csv`. |
| `--repetitions N` | Number of timed repetitions per path; the median is reported. Must be a positive integer. Default: `5`. |
| `--help`, `-h` | Show the benchmark usage text and exit. |

## Running the tests

```sh
cmake -S . -B build -G Ninja -DBUILD_TESTING=ON
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

The tests cover the filters and adjustments, check that the CPU (`cv::Mat`) and GPU (`cv::UMat`) versions give the same result, and make sure an image comes back unchanged after saving and loading it. GitHub Actions runs them on every push and pull request.

## How the benchmark works

Each filter or adjustment is timed on three paths:

| Path | How it runs |
|---|---|
| Single-threaded CPU | OpenCV limited to one thread with `cv::setNumThreads(1)` |
| Multi-threaded CPU | OpenCV with its default thread count |
| GPU | Upload the image to a `cv::UMat`, run the operation via OpenCL, download the result back to the CPU |

On each path the operation first runs once untimed. That warm-up soaks up one-time setup costs, like OpenCL compiling its kernels and allocating buffers. Then it runs 5 more times and the app reports the median, since one slow run would throw off an average.

GPU work is asynchronous, so the timer would normally stop as soon as the work was queued. To avoid that, `cv::ocl::finish()` is called before and after each run. The GPU time is end to end: it includes the upload, the operation itself and the download, so it reflects the cost of actually using the GPU rather than just the kernel. The first-time costs (kernel compilation, buffer allocation) stay outside the timer because of the warm-up run.

## Architecture

It's one process with one window, and all of the app's own code runs on the main thread. The UI loop calls the image code directly. The only parallel work happens inside OpenCV, either in its CPU thread pool or on the GPU through OpenCL.

```mermaid
flowchart TB
    subgraph Platform["Platform layer"]
        GLFW["GLFW<br/>window + input"]
        GL["OpenGL 3<br/>rendering"]
        NFD["Native File Dialog<br/>(GTK / Win32)"]
    end

    subgraph App["Application"]
        Main["main.cpp<br/>init, frame loop, cleanup"]
        UI["ImageEditorUI<br/>menu bar, sidebar,<br/>image view, timings panel"]
        State["EditorUiState<br/>slider values, sidebar flag,<br/>last operation name"]
    end

    subgraph Core["Image core"]
        EI["EditableImage<br/>original / base / current<br/>load, save"]
        IP["ImageProcessor<br/>filters + adjustments<br/>(cv::Mat and cv::UMat)"]
        BM["Benchmark<br/>1T CPU / MT CPU / GPU<br/>timing, median of 5"]
    end

    TU["TextureUploader<br/>cv::Mat → GL texture"]

    subgraph Libs["Libraries"]
        ImGui["Dear ImGui"]
        CV["OpenCV<br/>core, imgproc, imgcodecs"]
        OCL["OpenCL runtime<br/>(via OpenCV T-API)"]
    end

    Main --> GLFW
    Main --> ImGui
    Main -->|owns, passes by reference| UI
    UI --> State
    UI --> EI
    UI --> BM
    UI --> IP
    UI --> TU
    UI --> NFD
    UI --> ImGui
    BM -->|runs operations from| IP
    EI -->|benchmarks color conversion with| BM
    EI --> CV
    IP --> CV
    BM --> CV
    CV -->|cv::UMat| OCL
    TU --> GL
    ImGui --> GL
```

### Components

- `main.cpp` sets up GLFW, OpenGL and Dear ImGui. It owns the objects that live for the whole run (`EditableImage`, `EditorUiState`, `ImageProcessor`, `Benchmark` and the display texture id), hands references to them to a single `ImageEditorUI`, and calls its `draw()` every frame.
- `ImageEditorUI` is the controller. It turns menu clicks and slider changes into calls to the image code and decides when the on-screen texture needs refreshing. It also owns the sidebar icon texture.
- `EditorUiState` is a plain struct holding the slider values and layout flags, so that state doesn't live in the drawing code.
- `EditableImage` is the model. It keeps three RGB(A) buffers:

  | Buffer | Contents |
  |---|---|
  | `originalImage` | The image as loaded from disk. Never changed. |
  | `processingBaseImage` | The original with every filter applied so far, but no adjustments |
  | `currentImage` | The base with the current adjustments on top. This is what you see and what gets saved. |

  Because the base is kept apart from the current image, adjustments can always start from scratch instead of stacking.
- `ImageProcessor` has no state. Its operations take `cv::InputArray` / `cv::OutputArray`, or have separate `cv::Mat` and `cv::UMat` overloads, so one piece of code runs on the CPU when given a `cv::Mat` and on the GPU when given a `cv::UMat`.
- `Benchmark` times any operation shaped like `op(source, destination)` on the three paths. It remembers the latest result and also the one from loading the image, so "Original" can bring those timings back.
- `TextureUploader` copies a `cv::Mat` with 1, 3 or 4 channels into an OpenGL texture, and ImGui draws that with `ImGui::Image`.

## Data flow

### Frame loop

ImGui redraws the whole UI every frame, but the image is only reprocessed when a menu item or slider actually changed in that frame.

```mermaid
flowchart LR
    A["glfwPollEvents"] --> B["ImGui NewFrame"]
    B --> C["ImageEditorUI::draw"]
    C -->|"UI event?"| D["Process image<br/>(benchmark + update buffers)"]
    D --> E["TextureUploader<br/>currentImage → texture"]
    C -->|no event| F
    E --> F["ImGui::Render +<br/>OpenGL draw"]
    F --> G["glfwSwapBuffers"]
    G --> A
```

### Opening an image

```mermaid
sequenceDiagram
    actor User
    participant UI as ImageEditorUI
    participant NFD as File dialog
    participant EI as EditableImage
    participant BM as Benchmark
    participant TU as TextureUploader

    User->>UI: File → Open / "Open Image"
    UI->>NFD: NFD_OpenDialogU8_With(png, jpg, bmp, tiff)
    NFD-->>UI: path
    UI->>EI: load(path, benchmark)
    EI->>EI: cv::imread → BGR cv::Mat
    EI->>BM: run(BGR→RGB conversion)
    BM-->>EI: RGB image (multi-threaded output) + timings
    EI->>EI: copy into original, base and current
    EI->>BM: setOriginalResult(lastResult)
    UI->>UI: reset sliders in EditorUiState
    UI->>TU: uploadTexture(currentImage)
```

### Applying a filter

Filters (Grayscale, Gaussian Blur, Median Blur, Sharpening) build on each other. Each one runs on the current base image, and its output becomes the new base. After that the current adjustments get reapplied on top.

```mermaid
flowchart LR
    Base["processingBaseImage"] -->|"Benchmark::run(filter)<br/>1T CPU, MT CPU, GPU"| Out["filtered image<br/>(MT CPU output)"]
    Out --> Cur["currentImage"]
    Cur -->|copy| Base2["processingBaseImage<br/>(new base)"]
    Base2 -->|"applyAdjustments(sliders)<br/>not timed"| Cur2["currentImage"]
    Cur2 --> Tex["GL texture"]
```

### Changing an adjustment

Adjustments (Brightness, Contrast, Saturation, Warmth, Invert Colors) never touch the base image. Put a slider back to 0 and you get exactly the base back.

```mermaid
flowchart LR
    S["Slider / checkbox<br/>EditorUiState"] -->|values captured in lambda| Op["applyAdjustments"]
    Base["processingBaseImage<br/>(unchanged)"] -->|"Benchmark::run(op)"| Op
    Op --> Cur["currentImage"]
    Cur --> Tex["GL texture"]
```

`applyAdjustments` always does its steps in this order:

```mermaid
flowchart LR
    In["source"] --> BC["brightness + contrast<br/>convertTo(α, β)"]
    BC --> Sat["saturation<br/>RGB→HSV, scale S, HSV→RGB"]
    Sat --> W["warmth<br/>R + w, B − w"]
    W --> Inv["invert<br/>bitwise_not"]
    Inv --> Out["result"]
```

Grayscale images have only one channel, so saturation and warmth are skipped for them.

### Inside a benchmark run

The three paths run the same operation on the same input, one after another. Only the multi-threaded CPU output ends up on screen. The other two are computed just so they can be timed.

```mermaid
flowchart TB
    In["input cv::Mat"] --> P1
    In --> P2
    In --> P3

    subgraph P1["Single-threaded CPU"]
        direction TB
        a1["setNumThreads(1)"] --> a2["warm-up + 5 timed runs"] --> a3["median"]
    end
    subgraph P2["Multi-threaded CPU"]
        direction TB
        b1["restore thread count"] --> b2["warm-up + 5 timed runs"] --> b3["median"]
    end
    subgraph P3["GPU (if OpenCL available)"]
        direction TB
        c1["warm-up + finish()"] --> c2["5 × (finish, upload, run, download, finish)"] --> c3["median"]
    end

    P2 -->|output| Result["image shown in editor"]
    P1 --> R["BenchmarkResult<br/>1T ms, MT ms, GPU e2e ms"]
    P2 --> R
    P3 --> R
    R --> M["timings panel in sidebar:<br/>times, bars, GPU speedup"]
```

### Restoring the original and saving

"Original" copies `originalImage` into both `processingBaseImage` and `currentImage`, sets every adjustment back to 0, and shows the timings from when the image was loaded.

Save and Save As convert `currentImage` from RGB(A) back to BGR(A) and write it with `cv::imwrite`, which picks the format from the file extension. Save As also remembers the new path.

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

[1] R. C. Gonzalez and R. E. Woods, *Digital Image Processing*, 4th ed. Pearson, 2018.
[2] R. Szeliski, *Computer Vision: Algorithms and Applications*, 2nd ed. Springer, 2022. doi: 10.1007/978-3-030-34372-9.
[3] W.-M. W. Hwu, D. B. Kirk, and I. El Hajj, *Programming Massively Parallel Processors: A Hands-on Approach*, 4th ed. Morgan Kaufmann, 2022.
[4] G. Bradski and A. Kaehler, *Learning OpenCV: Computer Vision with the OpenCV Library*. O'Reilly Media, 2008.
[5] A. Munshi, B. R. Gaster, T. G. Mattson, and D. Ginsburg, *OpenCL Programming Guide*. Addison-Wesley Professional, 2011.
