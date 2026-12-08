#pragma once

#include <string>

struct EditorUiState
{
    int brightness = 0;
    int contrast = 0;
    int saturation = 0;
    int warmth = 0;
    bool invertColors = false;
    bool sidebarOpen = true;
    float mainMenuBarHeight = 0.0f;
    std::string lastOperation; // shown above the benchmark timings
};
