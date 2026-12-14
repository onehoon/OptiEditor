#pragma once

#include <vector>

namespace optieditor::npp {
struct PanelControlRect {
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
    int Right() const { return x + width; }
};

struct PanelRowMeasures {
    int labelWidth = 0;
    int labelHeight = 0;
    int editorVisibleHeight = 0;
    int editorWindowHeight = 0;
    int removeHeight = 0;
    bool hasSectionHeader = false;
};

enum class PanelLayoutMode { singleLine, stacked };

struct PanelRowGeometry {
    PanelControlRect sectionHeader;
    PanelControlRect sectionDivider;
    PanelControlRect label;
    PanelControlRect editor;
    PanelControlRect remove;
    int top = 0;
    int height = 0;
    int editorVisibleHeight = 0;
    bool hasSectionHeader = false;
};

struct PanelLayoutParameters {
    int width = 0;
    int initialY = 0;
    int margin = 0;
    int minimumLabelWidth = 0;
    int maximumLabelWidth = 0;
    int minimumEditorWidth = 0;
    int labelEditorGap = 0;
    int keyIndent = 0;
    int editorRemoveGap = 0;
    int removeWidth = 0;
    int headerHeight = 0;
    int headerGap = 0;
    int sectionGap = 0;
    int dividerHeight = 0;
    int rowPadding = 0;
    int stackedGap = 0;
    int bottomPadding = 0;
    std::vector<PanelRowMeasures> rows;
};

struct PanelLayoutResult {
    PanelLayoutMode mode = PanelLayoutMode::singleLine;
    int contentHeight = 0;
    int editorRight = 0;
    int editorWidth = 0;
    int removeRight = 0;
    std::vector<PanelRowGeometry> rows;
};

PanelLayoutResult CalculatePanelLayout(const PanelLayoutParameters& parameters);
}
