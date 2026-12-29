#include "ImageEditorUI.h"

#include <algorithm>
#include <filesystem>
#include <iostream>
#include <string>
#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

#include "Benchmark.h"
#include "EditableImage.h"
#include "EditorUiState.h"
#include "TextureUploader.h"
#include "ImageProcessor.h"
#include "nfd.h"

ImageEditorUI::ImageEditorUI(EditableImage& image, EditorUiState& state, ImageProcessor& processor,
                             Benchmark& benchmark, GLuint& texture)
    : image(image), state(state), processor(processor), benchmark(benchmark), texture(texture)
{
    loadSidebarIcon();
}

ImageEditorUI::~ImageEditorUI()
{
    if (sidebarTexture != 0)
        glDeleteTextures(1, &sidebarTexture);
}

void ImageEditorUI::loadSidebarIcon()
{
    const std::string iconPath = ASSETS_DIR "/hide-sidebar-icon.png";
    if (!std::filesystem::exists(iconPath))
        return;

    cv::Mat icon = cv::imread(iconPath, cv::IMREAD_UNCHANGED);
    cv::cvtColor(icon, icon, cv::COLOR_BGR2RGBA);

    TextureUploader::uploadTexture(icon, sidebarTexture);
}

void ImageEditorUI::openImage() const
{
    nfdu8char_t* selectedPath = nullptr;
    constexpr nfdu8filteritem_t filters[1] = {{.name = "Images", .spec = "png,jpg,jpeg,bmp,tiff"}};
    const nfdopendialogu8args_t args = {.filterList = filters, .filterCount = 1};
    const nfdresult_t result = NFD_OpenDialogU8_With(&selectedPath, &args);
    if (result != NFD_OKAY)
    {
        if (result == NFD_ERROR)
            std::cerr << "Open dialog error: " << NFD_GetError() << '\n';
        return;
    }

    const std::string path = selectedPath;
    NFD_FreePathU8(selectedPath);
    if (!image.load(path, benchmark))
    {
        std::cerr << "Failed to load image: " << path << '\n';
        return;
    }

    state.brightness = 0;
    state.contrast = 0;
    state.saturation = 0;
    state.warmth = 0;
    state.invertColors = false;
    state.lastOperation = "Load (BGR to RGB)";
    TextureUploader::uploadTexture(image.getImage(), texture);
}

void ImageEditorUI::drawAboutPopup()
{
    constexpr const char* popupId = "About##popup";
    if (aboutRequested)
    {
        ImGui::OpenPopup(popupId);
        aboutRequested = false;
    }

    // Match the rest of the app: dark panel background and grey separators.
    ImGui::PushStyleColor(ImGuiCol_PopupBg, ImVec4(0.145f, 0.145f, 0.149f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_Separator, ImVec4(0.30f, 0.30f, 0.30f, 1.0f));

    const ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));

    if (ImGui::BeginPopupModal(popupId, nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoTitleBar))
    {
        ImGui::Text("Parallel Image Processing");
        ImGui::TextDisabled("Bachelor's Thesis");
        ImGui::Separator();

        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 340.0f);
        ImGui::TextWrapped(
            "A desktop image editor that applies filters and adjustments, and benchmarks "
            "them across single-threaded CPU, multi-threaded CPU, and GPU (OpenCL) paths.");
        ImGui::PopTextWrapPos();

        ImGui::Spacing();
        ImGui::Separator();
        ImGui::TextDisabled("Headless benchmark (CLI)");
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 340.0f);
        ImGui::TextWrapped(
            "--benchmark: runs every operation at several image sizes on the "
            "single-threaded CPU, multi-threaded CPU and GPU paths and writes "
            "the timings as CSV instead of opening the editor.");
        ImGui::TextWrapped("--path PATH / --output PATH: CSV file to write (default: benchmark_results.csv).");
        ImGui::TextWrapped("--repetitions N: timed repetitions per path, median reported (default: 5).");
        ImGui::TextWrapped("Example: parallel_image_processing --benchmark --path results.csv --repetitions 20");
        ImGui::PopTextWrapPos();

        ImGui::Spacing();
        ImGui::Separator();
        ImGui::TextDisabled("Built with");
        ImGui::BulletText("OpenCV");
        ImGui::BulletText("Dear ImGui");
        ImGui::BulletText("GLFW / OpenGL");
        ImGui::BulletText("Native File Dialog Extended");
        ImGui::Spacing();

        // Same button identity as the "Open Image" button.
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 14.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(8.0f, 6.0f));
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.25f, 0.25f, 0.25f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.35f, 0.35f, 0.35f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.45f, 0.45f, 0.45f, 1.0f));
        if (ImGui::Button("Close", ImVec2(120.0f, 0.0f)) || ImGui::IsKeyPressed(ImGuiKey_Escape))
            ImGui::CloseCurrentPopup();
        ImGui::PopStyleColor(3);
        ImGui::PopStyleVar(2);

        ImGui::EndPopup();
    }

    ImGui::PopStyleColor(2); // PopupBg, Separator
}

void ImageEditorUI::drawBenchmarkPanel() const
{
    const BenchmarkResult& result = benchmark.getLastResult();
    const cv::Mat& current = image.getImage();

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();
    ImGui::TextUnformatted(state.lastOperation.c_str());
    ImGui::TextDisabled("%d x %d, %d channel(s)", current.cols, current.rows, current.channels());
    ImGui::Spacing();

    // Bars are scaled to the slowest path; the fastest one is drawn brighter.
    const double gpuMs = result.gpuPathMeasured ? result.gpuMs : 0.0;
    const double slowest = std::max({result.singleThreadedCpuMs, result.multiThreadedCpuMs, gpuMs});
    double fastest = std::min(result.singleThreadedCpuMs, result.multiThreadedCpuMs);
    if (result.gpuPathMeasured)
        fastest = std::min(fastest, gpuMs);

    // Timings start after the widest label ("CPU MT"), plus a gap, so they never overlap it.
    const float timeColumnX = ImGui::GetCursorPosX() + ImGui::CalcTextSize("CPU MT").x + 16.0f;

    auto drawRow = [&](const char* label, const double ms, const bool measured)
    {
        ImGui::TextUnformatted(label);
        ImGui::SameLine(timeColumnX);
        if (!measured)
        {
            ImGui::TextDisabled("n/a");
            return;
        }
        ImGui::Text("%.2f ms", ms);

        const float shade = ms == fastest ? 0.75f : 0.40f;
        ImGui::PushStyleColor(ImGuiCol_PlotHistogram, ImVec4(shade, shade, shade, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0.20f, 0.20f, 0.20f, 1.0f));
        ImGui::ProgressBar(slowest > 0.0 ? static_cast<float>(ms / slowest) : 0.0f, ImVec2(-1.0f, 4.0f), "");
        ImGui::PopStyleColor(2);
    };

    drawRow("CPU 1T", result.singleThreadedCpuMs, true);
    drawRow("CPU MT", result.multiThreadedCpuMs, true);
    drawRow("GPU e2e", gpuMs, result.gpuPathMeasured);

    if (result.gpuPathMeasured && gpuMs > 0.0)
    {
        ImGui::Spacing();
        ImGui::TextUnformatted("GPU speedup");
        ImGui::Text("%.1fx vs CPU 1T", result.singleThreadedCpuMs / gpuMs);
        ImGui::Text("%.1fx vs CPU MT", result.multiThreadedCpuMs / gpuMs);
    }
}

void ImageEditorUI::draw(const ImVec2& displaySize, ImFont* font, GLFWwindow* window)
{
    auto measureAndSetImage = [&](const char* name, const cv::Mat& source, auto operation)
    {
        cv::Mat processedImage;
        benchmark.run(source, operation, processedImage);
        image.setImage(processedImage);
        state.lastOperation = name;
    };
    auto applyCurrentAdjustments = [&]()
    {
        processor.applyAdjustments(image.getProcessingBaseImage(), image.getImage(), state.brightness,
                                   state.contrast, state.saturation, state.warmth, state.invertColors);
    };

    ImGui::PushFont(font);
    ImGui::SetNextWindowSize(ImVec2(displaySize.x, displaySize.y));
    bool open = true;
    if (ImGui::BeginMainMenuBar())
    {
        state.mainMenuBarHeight = ImGui::GetWindowSize().y;
        ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImVec4(0.35f, 0.35f, 0.35f, 1));
        ImGui::PushStyleColor(ImGuiCol_HeaderActive, ImVec4(0.45f, 0.45f, 0.45f, 1));
        if (ImGui::BeginMenu("File"))
        {
            if (ImGui::MenuItem("Open", "Ctrl+O"))
            {
                openImage();
            }
            ImGui::BeginDisabled(image.getImage().empty());
            if (ImGui::MenuItem("Save", "Ctrl+S"))
            {
                if (!image.save())
                    std::cerr << "Failed to save image.\n";
            }
            ImGui::EndDisabled();
            ImGui::BeginDisabled(image.getImage().empty());
            if (ImGui::MenuItem("Save as..."))
            {
                constexpr nfdu8filteritem_t filters[1] = {{.name = "Images", .spec = "png,jpg,jpeg,bmp,tiff"}};
                nfdsavedialogu8args_t args = {.filterList = nullptr};
                args.filterList = filters;
                args.filterCount = 1;

                nfdu8char_t* selectedPath = nullptr;
                const nfdresult_t result = NFD_SaveDialogU8_With(&selectedPath, &args);
                if (result == NFD_OKAY)
                {
                    const std::string savePath = selectedPath;
                    NFD_FreePathU8(selectedPath);
                    if (!image.saveAs(savePath))
                        std::cerr << "Failed to save image.\n";
                }
                else if (result == NFD_ERROR)
                {
                    std::cerr << "Save dialog error: " << NFD_GetError() << '\n';
                }
            }
            ImGui::EndDisabled();
            if (ImGui::MenuItem("Exit"))
            {
                glfwSetWindowShouldClose(window, GLFW_TRUE);
            }
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Help"))
        {
            if (ImGui::MenuItem("About"))
                aboutRequested = true;
            ImGui::EndMenu();
        }
        ImGui::PopStyleColor(2);

        if (!image.getImage().empty())
        {
            ImGui::SetCursorPosX(ImGui::GetWindowWidth() - 30);
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.35f, 0.35f, 0.35f, 1));
            ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.45f, 0.45f, 0.45f, 1));
            if (ImGui::ImageButton("sidebar_toggle",
                                   static_cast<ImTextureID>(static_cast<intptr_t>(sidebarTexture)), ImVec2(20, 20)))
            {
                state.sidebarOpen = !state.sidebarOpen;
            }
            ImGui::PopStyleColor(3);
        }
        ImGui::EndMainMenuBar();
    }

    drawAboutPopup();

    ImGui::SetNextWindowPos(ImVec2(0.0f, state.mainMenuBarHeight));
    ImGui::SetNextWindowSize(ImVec2(displaySize.x, displaySize.y - state.mainMenuBarHeight));
    ImGui::Begin("Parallel Image Processing", &open,
                 ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoTitleBar |
                 ImGuiWindowFlags_NoBringToFrontOnFocus);

    if (image.getImage().empty())
    {
        const float fontHeight = ImGui::GetTextLineHeight();
        float fontSize = ImGui::CalcTextSize("No image loaded").x;
        ImGui::SetCursorPos(
            ImVec2(ImGui::GetWindowSize().x / 2 - fontSize / 2, ImGui::GetWindowSize().y / 2 - fontHeight * 1.5f));
        ImGui::Text("No image loaded");
        fontSize = ImGui::CalcTextSize("Open an image to start processing").x;
        ImGui::SetCursorPos(ImVec2(ImGui::GetWindowSize().x / 2 - fontSize / 2, ImGui::GetWindowSize().y / 2));
        ImGui::Text("Open an image to start processing.");
        fontSize = ImGui::CalcTextSize("Open Image").x;

        ImGui::SetCursorPos(ImVec2(ImGui::GetWindowSize().x / 2 - fontSize / 2 - 8.0f,
                                   ImGui::GetWindowSize().y / 2 + fontHeight * 1.5f));
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 14.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(8.0f, 6.0f));
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.25f, 0.25f, 0.25f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.35f, 0.35f, 0.35f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.45f, 0.45f, 0.45f, 1.0f));
        if (ImGui::Button("Open Image"))
        {
            openImage();
        }

        ImGui::PopStyleVar(2);
        ImGui::PopStyleColor(3);
    }

    if (!image.getImage().empty())
    {
        float sidebarWidth = 0.0f;
        if (state.sidebarOpen)
        {
            sidebarWidth = std::clamp(ImGui::GetWindowSize().x * 0.2f, 200.0f, 250.0f);
        }

        // sidebar
        if (state.sidebarOpen)
        {
            const ImVec2 mainWindowPos = ImGui::GetWindowPos();
            const ImVec2 mainWindowSize = ImGui::GetWindowSize();
            ImGui::SetNextWindowSize(ImVec2(sidebarWidth, mainWindowSize.y));
            ImGui::SetNextWindowPos(ImVec2(mainWindowPos.x + mainWindowSize.x - sidebarWidth,
                                           mainWindowPos.y));
            ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.145f, 0.145f, 0.149f, 1.0f));
            ImGui::Begin("Sidebar", &state.sidebarOpen, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize);
            ImGui::PushStyleColor(ImGuiCol_Tab, ImVec4(0, 0, 0, 0));
            ImGui::PushStyleColor(ImGuiCol_TabHovered, ImVec4(0.35f, 0.35f, 0.35f, 1));
            ImGui::PushStyleColor(ImGuiCol_TabSelected, ImVec4(0.45f, 0.45f, 0.45f, 1));
            ImGui::PushStyleColor(ImGuiCol_TabSelectedOverline, ImVec4(0.45f, 0.45f, 0.45f, 1));
            ImGui::PushStyleColor(ImGuiCol_TabDimmed, ImVec4(0, 0, 0, 0));
            ImGui::PushStyleColor(ImGuiCol_TabDimmedSelected, ImVec4(0.45f, 0.45f, 0.45f, 1));
            ImGui::PushStyleColor(ImGuiCol_TabDimmedSelectedOverline, ImVec4(0.45f, 0.45f, 0.45f, 1));
            if (ImGui::BeginTabBar("tab_bar"))
            {
                if (ImGui::BeginTabItem("Filters"))
                {
                    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImVec4(0.35f, 0.35f, 0.35f, 1));
                    ImGui::PushStyleColor(ImGuiCol_HeaderActive, ImVec4(0.45f, 0.45f, 0.45f, 1));
                    if (ImGui::MenuItem("Original"))
                    {
                        image.restoreOriginal();
                        state.brightness = 0;
                        state.contrast = 0;
                        state.saturation = 0;
                        state.warmth = 0;
                        state.invertColors = false;
                        benchmark.setLastResult(benchmark.getOriginalResult());
                        state.lastOperation = "Load (BGR to RGB)";
                        TextureUploader::uploadTexture(image.getImage(), texture);
                    }

                    if (ImGui::MenuItem("Grayscale") && image.getImage().channels() >= 3)
                    {
                        measureAndSetImage("Grayscale", image.getProcessingBaseImage(), [this](const auto& source, auto& destination)
                        {
                            processor.toGrayscale(source, destination);
                        });
                        image.setProcessingBaseImage(image.getImage());
                        applyCurrentAdjustments();
                        TextureUploader::uploadTexture(image.getImage(), texture);
                    }
                    if (ImGui::MenuItem("Gaussian Blur"))
                    {
                        measureAndSetImage("Gaussian Blur", image.getProcessingBaseImage(), [this](const auto& source, auto& destination)
                        {
                            processor.gaussianBlur(source, destination);
                        });
                        image.setProcessingBaseImage(image.getImage());
                        applyCurrentAdjustments();
                        TextureUploader::uploadTexture(image.getImage(), texture);
                    }
                    if (ImGui::MenuItem("Median Blur"))
                    {
                        measureAndSetImage("Median Blur", image.getProcessingBaseImage(), [this](const auto& source, auto& destination)
                        {
                            processor.medianBlur(source, destination);
                        });
                        image.setProcessingBaseImage(image.getImage());
                        applyCurrentAdjustments();
                        TextureUploader::uploadTexture(image.getImage(), texture);
                    }

                    if (ImGui::MenuItem("Sharpening"))
                    {
                        measureAndSetImage("Sharpening", image.getProcessingBaseImage(), [this](const auto& source, auto& destination)
                        {
                            processor.sharpen(source, destination);
                        });
                        image.setProcessingBaseImage(image.getImage());
                        applyCurrentAdjustments();
                        TextureUploader::uploadTexture(image.getImage(), texture);
                    }
                    ImGui::PopStyleColor(2);
                    ImGui::EndTabItem();
                }
                if (ImGui::BeginTabItem("Adjustments"))
                {
                    ImGui::PushStyleColor(ImGuiCol_SliderGrab, ImVec4(0.35f, 0.35f, 0.35f, 1.0f));
                    ImGui::PushStyleColor(ImGuiCol_SliderGrabActive, ImVec4(0.45f, 0.45f, 0.45f, 1.0f));
                    ImGui::PushItemWidth(-1.0f);
                    ImGui::TextUnformatted("Brightness");
                    const char* changedAdjustment = nullptr; // the control the user just moved, if any
                    if (ImGui::SliderInt("##Brightness", &state.brightness, 0, 100))
                        changedAdjustment = "Brightness";
                    ImGui::Spacing();
                    ImGui::TextUnformatted("Contrast");
                    if (ImGui::SliderInt("##Contrast", &state.contrast, 0, 100))
                        changedAdjustment = "Contrast";
                    ImGui::Spacing();
                    ImGui::TextUnformatted("Saturation");
                    if (ImGui::SliderInt("##Saturation", &state.saturation, 0, 100))
                        changedAdjustment = "Saturation";
                    ImGui::Spacing();
                    ImGui::TextUnformatted("Warmth");
                    if (ImGui::SliderInt("##Warmth", &state.warmth, 0, 100))
                        changedAdjustment = "Warmth";
                    ImGui::Spacing();
                    if (ImGui::Checkbox("Invert Colors", &state.invertColors))
                        changedAdjustment = "Invert Colors";
                    ImGui::PopItemWidth();
                    ImGui::PopStyleColor(2);
                    if (changedAdjustment)
                    {
                        measureAndSetImage(changedAdjustment, image.getProcessingBaseImage(),
                            [this, brightness = state.brightness, contrast = state.contrast,
                             saturation = state.saturation, warmth = state.warmth,
                             invertColors = state.invertColors](const auto& source, auto& destination)
                            {
                                processor.applyAdjustments(source, destination, brightness, contrast,
                                                                saturation, warmth, invertColors);
                            });
                        TextureUploader::uploadTexture(image.getImage(), texture);
                    }
                    ImGui::EndTabItem();
                }
                ImGui::EndTabBar();
            }
            ImGui::PopStyleColor(7);
            drawBenchmarkPanel();
            ImGui::End();
            ImGui::PopStyleColor(1);
        }

        // image view
        constexpr float padding = 20.0f;
        const ImVec2 contentMin = ImGui::GetWindowContentRegionMin();
        const ImVec2 contentMax = ImGui::GetWindowContentRegionMax();
        const ImVec2 available(contentMax.x - contentMin.x - sidebarWidth - padding,
                               contentMax.y - contentMin.y - padding);

        const float aspectRatio = static_cast<float>(image.getImage().cols) / static_cast<float>(image.getImage().rows);

        float width = available.x;
        float height = width / aspectRatio;

        if (height > available.y)
        {
            height = available.y;
            width = height * aspectRatio;
        }

        // center image in the available area.
        const float offsetX = (available.x - width) * 0.5f;
        const float offsetY = (available.y - height) * 0.5f;

        const float contentLeft = contentMin.x;
        const float contentTop = contentMin.y;
        ImGui::SetCursorPos(ImVec2(contentLeft + padding * 0.5f + offsetX,
                                   contentTop + padding * 0.5f + offsetY));

        ImGui::Image(
            static_cast<ImTextureID>(static_cast<intptr_t>(texture)),
            ImVec2(width, height)
        );
    }

    ImGui::PopFont();
    ImGui::End();
}
