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
- **Benchmarking:** every filter, and every change to an adjustment, runs on all three paths. A panel in the sidebar, under the controls, shows the operation name, the image size, the time of each path with a bar (the fastest is highlighted), and the GPU speedup. If OpenCL is not available, the GPU row shows "n/a".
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

## Architecture

The application is a single-process, single-window desktop program. Everything runs on the main thread: the UI loop calls into the image code directly, and parallelism happens only *inside* OpenCV calls (its CPU thread pool, or OpenCL on the GPU).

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

- **`main.cpp`** creates the GLFW window, the OpenGL context and the Dear ImGui context, then owns the long-lived objects (`EditableImage`, `EditorUiState`, `ImageProcessor`, `Benchmark` and the display texture id). It builds one `ImageEditorUI` that holds references to all of them and calls `draw()` once per frame.
- **`ImageEditorUI`** is the controller. It turns UI events (menu clicks, slider changes) into calls on the image core and decides when the displayed texture must be refreshed. It also owns the sidebar icon texture.
- **`EditorUiState`** is a plain struct with the adjustment values and layout flags, kept separate from the drawing code.
- **`EditableImage`** is the model. It holds three RGB(A) buffers:

  | Buffer | Contents |
  |---|---|
  | `originalImage` | The image as loaded from disk, never modified |
  | `processingBaseImage` | Original + all filters applied so far, **without** adjustments |
  | `currentImage` | Base image + current adjustments; this is what is shown and saved |

  Keeping the base separate from the current image is what lets adjustments be recomputed from scratch instead of stacking.
- **`ImageProcessor`** is stateless. Every operation takes `cv::InputArray` / `cv::OutputArray` (or has `cv::Mat` and `cv::UMat` overloads), so the same code runs on the CPU with a `cv::Mat` and on the GPU with a `cv::UMat`.
- **`Benchmark`** runs any operation of the form `op(source, destination)` on the three paths and keeps the last result plus the result of the image load (so "Original" can show it again).
- **`TextureUploader`** copies a `cv::Mat` into an OpenGL texture (1, 3 or 4 channels), which ImGui then draws with `ImGui::Image`.

## Data flow

### Frame loop

Processing is event-driven inside an immediate-mode UI: nothing is recomputed unless a menu item or slider changed during this frame.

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

Filters (Grayscale, Gaussian Blur, Median Blur, Sharpening) are cumulative: each one is applied to the current base image and becomes the new base. The current adjustments are then reapplied on top.

```mermaid
flowchart LR
    Base["processingBaseImage"] -->|"Benchmark::run(filter)<br/>1T CPU, MT CPU, GPU"| Out["filtered image<br/>(MT CPU output)"]
    Out --> Cur["currentImage"]
    Cur -->|copy| Base2["processingBaseImage<br/>(new base)"]
    Base2 -->|"applyAdjustments(sliders)<br/>not timed"| Cur2["currentImage"]
    Cur2 --> Tex["GL texture"]
```

### Changing an adjustment

Adjustments (Brightness, Contrast, Saturation, Warmth, Invert Colors) never modify the base image, so moving a slider back to 0 returns exactly to the base.

```mermaid
flowchart LR
    S["Slider / checkbox<br/>EditorUiState"] -->|values captured in lambda| Op["applyAdjustments"]
    Base["processingBaseImage<br/>(unchanged)"] -->|"Benchmark::run(op)"| Op
    Op --> Cur["currentImage"]
    Cur --> Tex["GL texture"]
```

Inside `applyAdjustments` the steps run in a fixed order:

```mermaid
flowchart LR
    In["source"] --> BC["brightness + contrast<br/>convertTo(α, β)"]
    BC --> Sat["saturation<br/>RGB→HSV, scale S, HSV→RGB"]
    Sat --> W["warmth<br/>R + w, B − w"]
    W --> Inv["invert<br/>bitwise_not"]
    Inv --> Out["result"]
```

Saturation and warmth are skipped for single-channel (grayscale) images.

### Inside a benchmark run

The three paths run the same operation one after another on the same input. Only the multi-threaded CPU output is kept as the result shown to the user; the other outputs exist only to be timed.

```mermaid
flowchart TB
    In["input cv::Mat"] --> P1
    In --> P2
    In --> Up["copy to cv::UMat<br/>(not timed)"]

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
        c1["warm-up + finish()"] --> c2["5 × (finish, run, finish)"] --> c3["median"]
    end

    Up --> P3
    P2 -->|output| Result["image shown in editor"]
    P1 --> R["BenchmarkResult<br/>1T ms, MT ms, GPU ms"]
    P2 --> R
    P3 --> R
    R --> M["timings panel in sidebar:<br/>times, bars, GPU speedup"]
```

### Restoring the original and saving

- **Original:** `originalImage` is copied into both `processingBaseImage` and `currentImage`, all adjustments are reset to 0, and the timings from the image load are shown again.
- **Save / Save As:** `currentImage` is converted from RGB(A) back to BGR(A) and written with `cv::imwrite`; the format comes from the file extension. Save As also updates the stored path.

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
