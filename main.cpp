#include <GLFW/glfw3.h>
#include <opencv2/core/ocl.hpp>
#include <clocale>
#include <iostream>
#include <string>
#include <opencv2/opencv.hpp>

#include "backends/imgui_impl_glfw.h"
#include "backends/imgui_impl_opengl3.h"
#include "external/nfd/src/include/nfd.h"
#include "imgui.h"
#include "src/Benchmark.h"
#include "src/BenchmarkCli.h"
#include "src/EditableImage.h"
#include "src/EditorUiState.h"
#include "src/ImageProcessor.h"
#include "src/ImageEditorUI.h"

int main(int argc, char** argv)
{
    if (argc > 1)
    {
        if (std::string(argv[1]) == "--benchmark")
            return runBenchmarkCli(argc, argv);

        std::cerr << "Usage: " << argv[0] << " [--benchmark [--output PATH | --path PATH] [--repetitions N] [--help]]\n";
        return 2;
    }
    NFD_Init();
    // Native dialog initialization may adopt a locale that formats OpenCL
    // kernel constants with commas, which makes generated kernels invalid.
    std::setlocale(LC_NUMERIC, "C");

    if (!Benchmark::isGpuAvailable())
    {
        std::cerr << "No OpenCL GPU available; GPU timings will show n/a.\n";
    }

    if (!glfwInit())
        return 1;

#ifdef GLFW_WAYLAND_APP_ID
    // Sets the Wayland app-id (taskbar grouping). Hint added in GLFW 3.4;
    // guarded so the build also works against older GLFW (e.g. CI runners).
    glfwWindowHintString(GLFW_WAYLAND_APP_ID, "parallel-image-processing");
#endif
    GLFWwindow* window = glfwCreateWindow(1280, 720, "Parallel Image Processing", nullptr, nullptr);

    if (!window)
    {
        glfwTerminate();
        return 1;
    }

    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui::StyleColorsDark();
    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init("#version 130");

    const ImGuiIO& io = ImGui::GetIO();
    ImFont* font = io.Fonts->AddFontFromFileTTF(ASSETS_DIR "/fonts/ARIAL.TTF");

    GLuint texture = 0;

    EditableImage editableImage;
    EditorUiState uiState;
    ImageProcessor imageProcessor;
    Benchmark benchmark;
    {
        ImageEditorUI editorUi(editableImage, uiState, imageProcessor, benchmark, texture);
        while (!glfwWindowShouldClose(window))
        {
            glfwPollEvents();

            ImGui_ImplOpenGL3_NewFrame();
            ImGui_ImplGlfw_NewFrame();
            ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.11f, 0.11f, 0.11f, 1.0f));
            ImGui::NewFrame();
            editorUi.draw(io.DisplaySize, font, window);
            ImGui::Render();
            ImGui::PopStyleColor(1);

            int width, height;
            glfwGetFramebufferSize(window, &width, &height);
            glViewport(0, 0, width, height);
            glClearColor(0.1f, 0.1f, 0.1f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT);

            ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());

            glfwSwapBuffers(window);
        }
    }

    // clean up
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();

    if (texture != 0)
    {
        glDeleteTextures(1, &texture);
    }
    glfwDestroyWindow(window);
    glfwTerminate();

    NFD_Quit();
    return 0;
}
