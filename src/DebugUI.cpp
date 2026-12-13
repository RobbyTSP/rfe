#include "rfe/DebugUI.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

namespace rfe {

void DebugUI::pushFrametime(float cpuMs, float gpuMs) {
    cpuHistory_[histHead_] = std::isfinite(cpuMs) ? std::clamp(cpuMs, 0.0f, 200.0f) : 0.0f;
    gpuHistory_[histHead_] = std::isfinite(gpuMs) ? std::clamp(gpuMs, 0.0f, 200.0f) : 0.0f;
    histHead_ = (histHead_ + 1) % kHistorySize;
    if (histCount_ < kHistorySize) ++histCount_;
}

float DebugUI::avgCpuMs() const {
    if (histCount_ == 0) return 0.0f;
    float sum = 0.0f;
    for (size_t i = 0; i < histCount_; ++i) sum += cpuHistory_[i];
    return sum / static_cast<float>(histCount_);
}

float DebugUI::avgGpuMs() const {
    if (histCount_ == 0) return 0.0f;
    float sum = 0.0f;
    for (size_t i = 0; i < histCount_; ++i) sum += gpuHistory_[i];
    return sum / static_cast<float>(histCount_);
}

void DebugUI::beginFrame(VkCommandBuffer cmd, HudRenderer& hud,
                         float mouseX, float mouseY, bool mouseDown, bool mouseClicked) {
    cmd_ = cmd;
    hud_ = &hud;
    mouseX_ = mouseX;
    mouseY_ = mouseY;
    mouseDown_ = mouseDown;
    mouseClicked_ = mouseClicked;
    wantsMouse_ = (activeSliderId_ != 0u);
    nextWidgetId_ = 1u;
    inRow_ = false;
    if (!mouseDown_) {
        activeSliderId_ = 0u;
    }
}

void DebugUI::endFrame() {
    cmd_ = VK_NULL_HANDLE;
    hud_ = nullptr;
}

bool DebugUI::pointInRect(float x, float y, float w, float h) const {
    return (mouseX_ >= x && mouseX_ <= x + w && mouseY_ >= y && mouseY_ <= y + h);
}

void DebugUI::beginPanel(const std::string& title, float x, float y, float w, float h) {
    panelX_ = x;
    panelY_ = y;
    panelW_ = w;
    panelH_ = h;
    cursorY_ = y + 32.0f;
    inRow_ = false;

    if (pointInRect(x, y, w, h)) {
        wantsMouse_ = true;
    }
    if (!hud_) return;

    // Outer border + dark translucent glass body + title header bar
    hud_->drawRect(cmd_, x - 1.0f, y - 1.0f, w + 2.0f, h + 2.0f, {0.26f, 0.56f, 0.78f, 0.62f});
    hud_->drawRect(cmd_, x, y, w, h, {0.03f, 0.05f, 0.09f, 0.91f});
    hud_->drawRect(cmd_, x, y, w, 26.0f, {0.08f, 0.16f, 0.26f, 0.95f});
    hud_->drawText(cmd_, title, x + padX_, y + 6.0f, 0.62f, {0.42f, 0.95f, 0.80f, 1.0f});
}

void DebugUI::endPanel() {
    inRow_ = false;
}

void DebugUI::section(const std::string& title) {
    if (!hud_) return;
    cursorY_ += 4.0f;
    float innerW = panelW_ - 2.0f * padX_;
    hud_->drawRect(cmd_, panelX_ + padX_, cursorY_, innerW, 1.0f, {0.22f, 0.42f, 0.62f, 0.55f});
    cursorY_ += 4.0f;
    hud_->drawText(cmd_, title, panelX_ + padX_, cursorY_, 0.56f, {1.0f, 0.84f, 0.36f, 0.96f});
    cursorY_ += 18.0f;
}

void DebugUI::label(const std::string& text, const glm::vec4& color) {
    if (!hud_) return;
    hud_->drawText(cmd_, text, panelX_ + padX_, cursorY_, 0.55f, color);
    cursorY_ += 18.0f;
}

void DebugUI::beginRow(int columns, float gap) {
    inRow_ = true;
    rowCols_ = std::max(1, columns);
    rowColIdx_ = 0;
    rowGap_ = gap;
    rowHeight_ = 22.0f;
}

void DebugUI::endRow() {
    if (inRow_ && rowColIdx_ > 0) {
        cursorY_ += rowHeight_ + 5.0f;
    }
    inRow_ = false;
    rowColIdx_ = 0;
}

void DebugUI::advanceCursor(float rowH) {
    if (!inRow_) {
        cursorY_ += rowH;
    } else {
        ++rowColIdx_;
        if (rowColIdx_ >= rowCols_) {
            rowColIdx_ = 0;
            cursorY_ += rowH;
        }
    }
}

bool DebugUI::checkbox(const std::string& text, bool& value) {
    uint32_t id = nextWidgetId_++;
    (void)id;
    float innerW = panelW_ - 2.0f * padX_;
    float x = panelX_ + padX_;
    float y = cursorY_;
    float w = inRow_ ? (innerW - rowGap_ * static_cast<float>(rowCols_ - 1)) / static_cast<float>(rowCols_) : innerW;
    if (inRow_) x += static_cast<float>(rowColIdx_) * (w + rowGap_);
    float h = 20.0f;

    bool hovered = pointInRect(x, y, w, h);
    bool toggled = false;
    if (hovered && mouseClicked_) {
        value = !value;
        toggled = true;
    }

    if (hud_) {
        if (hovered) {
            hud_->drawRect(cmd_, x - 2.0f, y - 1.0f, w + 4.0f, h + 1.0f, {0.14f, 0.28f, 0.42f, 0.42f});
        }
        // Checkbox box
        hud_->drawRect(cmd_, x, y + 2.0f, 14.0f, 14.0f, {0.18f, 0.25f, 0.34f, 0.95f});
        if (value) {
            hud_->drawRect(cmd_, x + 3.0f, y + 5.0f, 8.0f, 8.0f, {0.28f, 0.92f, 0.62f, 1.0f});
        }
        hud_->drawText(cmd_, text, x + 20.0f, y + 2.0f, 0.55f,
                       value ? glm::vec4(0.95f, 0.98f, 1.0f, 1.0f) : glm::vec4(0.74f, 0.80f, 0.88f, 0.90f));
    }

    advanceCursor(22.0f);
    return toggled;
}

bool DebugUI::sliderFloat(const std::string& text, float& value, float minVal, float maxVal, const char* valueFmt) {
    if (inRow_) endRow();
    uint32_t id = nextWidgetId_++;
    float innerW = panelW_ - 2.0f * padX_;
    float x = panelX_ + padX_;
    float y = cursorY_;

    float labelW = 148.0f;
    float trackX = x + labelW;
    float trackW = std::max(80.0f, innerW - labelW - 58.0f);
    float trackY = y + 3.0f;
    float trackH = 14.0f;

    bool hovered = pointInRect(trackX - 4.0f, trackY - 3.0f, trackW + 8.0f, trackH + 6.0f);
    bool changed = false;

    if (hovered && mouseClicked_) {
        activeSliderId_ = id;
    }
    if (activeSliderId_ == id && mouseDown_) {
        wantsMouse_ = true;
        float t = std::clamp((mouseX_ - trackX) / trackW, 0.0f, 1.0f);
        float newVal = minVal + t * (maxVal - minVal);
        if (std::abs(newVal - value) > 1e-5f) {
            value = newVal;
            changed = true;
        }
    }

    float norm = (maxVal > minVal) ? std::clamp((value - minVal) / (maxVal - minVal), 0.0f, 1.0f) : 0.0f;

    if (hud_) {
        hud_->drawText(cmd_, text, x, y + 2.0f, 0.54f, {0.86f, 0.92f, 0.98f, 0.95f});

        // Track background + active fill + grab thumb
        hud_->drawRect(cmd_, trackX, trackY, trackW, trackH, {0.11f, 0.16f, 0.22f, 0.95f});
        glm::vec4 fillCol = (activeSliderId_ == id)
            ? glm::vec4(0.32f, 0.94f, 0.74f, 0.95f)
            : (hovered ? glm::vec4(0.28f, 0.78f, 0.98f, 0.90f) : glm::vec4(0.20f, 0.62f, 0.88f, 0.88f));
        hud_->drawRect(cmd_, trackX, trackY, trackW * norm, trackH, fillCol);

        float thumbX = trackX + trackW * norm - 3.0f;
        hud_->drawRect(cmd_, thumbX, trackY - 2.0f, 6.0f, trackH + 4.0f, {0.96f, 0.98f, 1.0f, 1.0f});

        char valBuf[32];
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wformat-nonliteral"
#endif
        std::snprintf(valBuf, sizeof(valBuf), valueFmt ? valueFmt : "%.2f", value);
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif
        hud_->drawText(cmd_, valBuf, trackX + trackW + 8.0f, y + 2.0f, 0.54f, {1.0f, 0.88f, 0.45f, 1.0f});
    }

    cursorY_ += 23.0f;
    return changed;
}

bool DebugUI::button(const std::string& text, float width, bool highlighted) {
    uint32_t id = nextWidgetId_++;
    (void)id;
    float innerW = panelW_ - 2.0f * padX_;
    float x = panelX_ + padX_;
    float y = cursorY_;
    float w = (width > 1.0f) ? width
            : (inRow_ ? (innerW - rowGap_ * static_cast<float>(rowCols_ - 1)) / static_cast<float>(rowCols_) : innerW);
    if (inRow_) x += static_cast<float>(rowColIdx_) * (w + rowGap_);
    float h = inRow_ ? rowHeight_ : 23.0f;

    bool hovered = pointInRect(x, y, w, h);
    bool clicked = hovered && mouseClicked_;

    if (hud_) {
        glm::vec4 bg = highlighted
            ? glm::vec4(0.20f, 0.58f, 0.44f, 0.94f)
            : (hovered ? glm::vec4(0.20f, 0.36f, 0.54f, 0.95f) : glm::vec4(0.11f, 0.18f, 0.27f, 0.92f));
        glm::vec4 border = highlighted
            ? glm::vec4(0.42f, 0.96f, 0.72f, 0.90f)
            : (hovered ? glm::vec4(0.45f, 0.80f, 1.0f, 0.85f) : glm::vec4(0.22f, 0.34f, 0.48f, 0.65f));
        hud_->drawRect(cmd_, x, y, w, h, border);
        hud_->drawRect(cmd_, x + 1.0f, y + 1.0f, w - 2.0f, h - 2.0f, bg);
        hud_->drawText(cmd_, text, x + 6.0f, y + 4.0f, 0.52f, {0.96f, 0.98f, 1.0f, 1.0f});
    }

    advanceCursor(h + 5.0f);
    return clicked;
}

void DebugUI::plotFrametimeGraph(const std::string& title, float height, float maxMs) {
    if (!hud_) return;
    maxMs = std::isfinite(maxMs) ? std::max(maxMs, 0.1f) : 33.3f;
    float innerW = panelW_ - 2.0f * padX_;
    float x = panelX_ + padX_;
    float y = cursorY_;

    float sumV = 0.0f;
    std::vector<float> sorted;
    sorted.reserve(histCount_);
    for (size_t i = 0; i < histCount_; ++i) {
        float v = cpuHistory_[i];
        sumV += v;
        sorted.push_back(v);
    }
    float avgV = (histCount_ > 0) ? (sumV / static_cast<float>(histCount_)) : 0.0f;
    float p99V = avgV;
    if (!sorted.empty()) {
        std::sort(sorted.begin(), sorted.end());
        size_t idx99 = std::min(sorted.size() - 1, (sorted.size() * 99) / 100);
        p99V = sorted[idx99];
    }

    char hdr[112];
    std::snprintf(hdr, sizeof(hdr), "%s  AVG:%.1f  1%%:%.1f  GPU:%.1fms",
                  title.c_str(), avgV, p99V, avgGpuMs());
    hud_->drawText(cmd_, hdr, x, y, 0.52f, {0.95f, 0.88f, 0.48f, 1.0f});
    y += 16.0f;

    // Graph background box
    hud_->drawRect(cmd_, x, y, innerW, height, {0.06f, 0.09f, 0.14f, 0.95f});

    // Reference gridlines: 120 FPS (8.33ms) and 60 FPS (16.67ms)
    float y60 = y + height * (1.0f - std::clamp(16.67f / maxMs, 0.0f, 1.0f));
    float y120 = y + height * (1.0f - std::clamp(8.33f / maxMs, 0.0f, 1.0f));
    hud_->drawRect(cmd_, x, y60, innerW, 1.0f, {0.95f, 0.72f, 0.20f, 0.45f});
    hud_->drawRect(cmd_, x, y120, innerW, 1.0f, {0.25f, 0.90f, 0.55f, 0.40f});

    // Scrolling 120-frame bars (oldest left -> newest right)
    float barW = innerW / static_cast<float>(kHistorySize);
    size_t startIdx = (histCount_ < kHistorySize) ? 0 : histHead_;
    for (size_t i = 0; i < histCount_; ++i) {
        size_t idx = (startIdx + i) % kHistorySize;
        float cpuMs = cpuHistory_[idx];
        float gpuMs = gpuHistory_[idx];

        float hCpu = std::clamp(cpuMs / maxMs, 0.02f, 1.0f) * (height - 2.0f);
        float bx = x + static_cast<float>(i) * barW;
        float by = y + height - hCpu;
        glm::vec4 col = (cpuMs <= 8.5f)  ? glm::vec4(0.24f, 0.88f, 0.58f, 0.85f)
                      : (cpuMs <= 16.9f) ? glm::vec4(0.24f, 0.72f, 0.96f, 0.85f)
                      : (cpuMs <= 25.0f) ? glm::vec4(0.98f, 0.72f, 0.22f, 0.90f)
                                         : glm::vec4(0.96f, 0.26f, 0.22f, 0.92f);
        hud_->drawRect(cmd_, bx, by, std::max(1.0f, barW - 0.5f), hCpu, col);

        // Overlay bright white-gold dot for hardware GPU ms
        if (gpuMs > 0.01f) {
            float hGpu = std::clamp(gpuMs / maxMs, 0.02f, 1.0f) * (height - 2.0f);
            hud_->drawRect(cmd_, bx, y + height - hGpu, std::max(1.5f, barW), 2.0f, {1.0f, 0.95f, 0.65f, 0.95f});
        }
    }

    hud_->drawText(cmd_, "60FPS", x + innerW - 44.0f, y60 - 12.0f, 0.44f, {0.98f, 0.78f, 0.30f, 0.85f});
    cursorY_ = y + height + 8.0f;
}

} // namespace rfe
