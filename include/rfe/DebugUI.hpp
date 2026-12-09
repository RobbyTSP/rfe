#pragma once
#include "rfe/HudRenderer.hpp"
#include <glm/glm.hpp>
#include <array>
#include <cstdint>
#include <string>

namespace rfe {

// ============================================================================
// RFE Beta 0.8.5: Native Immediate-Mode In-Engine Debug-UI & Live-Inspector
//   - 100% dependency-free (rendered via rfe::HudRenderer, zero external UI libs)
//   - Interactive sliders, checkboxes, buttons, compact button rows & 120-frame
//     scrolling CPU/GPU frametime histogram graphs
// ============================================================================
class DebugUI {
public:
    static constexpr size_t kHistorySize = 120;

    DebugUI() = default;
    ~DebugUI() = default;

    // Push per-frame CPU & GPU millisecond samples into the 120-frame ring buffer
    void pushFrametime(float cpuMs, float gpuMs);

    // Begin/End immediate-mode UI frame (must be called inside HudRenderer::begin() pass)
    void beginFrame(VkCommandBuffer cmd, HudRenderer& hud,
                    float mouseX, float mouseY, bool mouseDown, bool mouseClicked);
    void endFrame();

    // Panel layout
    void beginPanel(const std::string& title, float x, float y, float w, float h);
    void endPanel();

    // Widgets
    void section(const std::string& title);
    void label(const std::string& text, const glm::vec4& color = {0.88f, 0.94f, 1.0f, 0.95f});
    bool checkbox(const std::string& text, bool& value);
    bool sliderFloat(const std::string& text, float& value, float minVal, float maxVal, const char* valueFmt = "%.2f");
    bool button(const std::string& text, float width = 0.0f, bool highlighted = false);

    // Horizontal compact row helper (e.g., 6 weather preset buttons on one line)
    void beginRow(int columns, float gap = 4.0f);
    void endRow();

    // 120-frame scrolling frametime histogram with 60/120 FPS reference lines + min/avg/max/1%-low stats
    void plotFrametimeGraph(const std::string& title, float height = 70.0f, float maxMs = 33.3f);

    // True when pointer hovers over any DebugUI panel or actively drags a slider
    bool wantsMouse() const { return wantsMouse_; }

    float avgCpuMs() const;
    float avgGpuMs() const;

private:
    bool pointInRect(float x, float y, float w, float h) const;
    void advanceCursor(float rowH);

    VkCommandBuffer cmd_ = VK_NULL_HANDLE;
    HudRenderer* hud_ = nullptr;

    float mouseX_ = 0.0f;
    float mouseY_ = 0.0f;
    bool mouseDown_ = false;
    bool mouseClicked_ = false;
    bool wantsMouse_ = false;

    uint32_t nextWidgetId_ = 1u;
    uint32_t activeSliderId_ = 0u;

    // Current panel cursor state
    float panelX_ = 0.0f;
    float panelY_ = 0.0f;
    float panelW_ = 0.0f;
    float panelH_ = 0.0f;
    float cursorY_ = 0.0f;
    float padX_ = 12.0f;

    // Optional horizontal row layout
    bool inRow_ = false;
    int rowCols_ = 1;
    int rowColIdx_ = 0;
    float rowGap_ = 4.0f;
    float rowHeight_ = 22.0f;

    // 120-frame scrolling frametime history
    std::array<float, kHistorySize> cpuHistory_{};
    std::array<float, kHistorySize> gpuHistory_{};
    size_t histHead_ = 0;
    size_t histCount_ = 0;
};

} // namespace rfe
