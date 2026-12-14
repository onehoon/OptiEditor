#include "OptiEditor/PanelLayout.h"

#include <algorithm>

namespace optieditor::npp {
PanelLayoutResult CalculatePanelLayout(const PanelLayoutParameters& parameters) {
    PanelLayoutResult result;
    result.rows.reserve(parameters.rows.size());

    const int left = std::max(parameters.margin, 0);
    const int right = std::max(parameters.width - left, left + 1);
    const int removeX = std::max(right - std::max(parameters.removeWidth, 1), left);
    const int editorRight = std::max(removeX - std::max(parameters.editorRemoveGap, 0), left + 1);
    const int available = std::max(editorRight - left, 1);
    const int minimumLabel = std::max(parameters.minimumLabelWidth, 1);
    const int minimumEditor = std::max(parameters.minimumEditorWidth, 1);
    const int maximumLabel = std::max(parameters.maximumLabelWidth, minimumLabel);
    const int labelGap = std::max(parameters.labelEditorGap, 0);
    const int keyLeft = left + std::max(parameters.keyIndent, 0);

    int widestLabel = minimumLabel;
    for (const auto& row : parameters.rows) widestLabel = std::max(widestLabel, row.labelWidth);
    const int desiredLabel = std::clamp(widestLabel, minimumLabel, maximumLabel);
    const int columnAvailable = std::max(editorRight - keyLeft, 1);
    const bool canFitSingleLine = columnAvailable >= minimumLabel + labelGap + minimumEditor;
    result.mode = canFitSingleLine ? PanelLayoutMode::singleLine : PanelLayoutMode::stacked;

    const int labelWidth = result.mode == PanelLayoutMode::singleLine
        ? std::min(desiredLabel, std::max(minimumLabel, columnAvailable - labelGap - minimumEditor))
        : columnAvailable;
    const int editorX = result.mode == PanelLayoutMode::singleLine ? keyLeft + labelWidth + labelGap : left;
    const int editorWidth = result.mode == PanelLayoutMode::singleLine
        ? std::max(editorRight - editorX, minimumEditor)
        : available;
    result.editorRight = editorX + editorWidth;
    result.editorWidth = editorWidth;
    result.removeRight = removeX + std::max(parameters.removeWidth, 1);

    int y = parameters.initialY;
    bool hasPreviousSection = false;
    for (const auto& measures : parameters.rows) {
        PanelRowGeometry row;
        row.hasSectionHeader = measures.hasSectionHeader;
        if (row.hasSectionHeader) {
            if (hasPreviousSection) {
                const int sectionGap = std::max(parameters.sectionGap, 0);
                const int dividerHeight = std::max(parameters.dividerHeight, 1);
                row.sectionDivider = {left, y + std::max((sectionGap - dividerHeight) / 2, 0),
                                      std::max(parameters.width - left * 2, 1), dividerHeight};
                y += sectionGap;
            }
            row.sectionHeader = {left, y, std::max(parameters.width - left * 2, 1), std::max(parameters.headerHeight, 1)};
            y += row.sectionHeader.height + std::max(parameters.headerGap, 0);
            hasPreviousSection = true;
        }

        row.top = y;
        row.editorVisibleHeight = std::max(measures.editorVisibleHeight, 1);
        const int editorWindowHeight = std::max(measures.editorWindowHeight, row.editorVisibleHeight);
        const int labelHeight = std::max(measures.labelHeight, 1);
        const int removeHeight = std::max(measures.removeHeight, 1);
        const int padding = std::max(parameters.rowPadding, 0);
        const int topPadding = measures.hasSectionHeader ? 0 : padding;

        if (result.mode == PanelLayoutMode::singleLine) {
            const int lineHeight = std::max({labelHeight, row.editorVisibleHeight, removeHeight});
            row.height = lineHeight + topPadding + padding;
            const int lineTop = row.top + topPadding + (row.height - topPadding - padding - lineHeight) / 2;
            row.label = {keyLeft, lineTop + (lineHeight - labelHeight) / 2, labelWidth, labelHeight};
            row.editor = {editorX, lineTop + (lineHeight - row.editorVisibleHeight) / 2, editorWidth, editorWindowHeight};
            row.remove = {removeX, lineTop + (lineHeight - removeHeight) / 2, std::max(parameters.removeWidth, 1), removeHeight};
        } else {
            const int labelLineHeight = std::max(labelHeight, removeHeight);
            const int gap = std::max(parameters.stackedGap, 0);
            row.height = topPadding + padding + labelLineHeight + gap + row.editorVisibleHeight;
            const int labelLineTop = row.top + topPadding;
            const int editorLineTop = labelLineTop + labelLineHeight + gap;
            row.label = {keyLeft, labelLineTop + (labelLineHeight - labelHeight) / 2, labelWidth, labelHeight};
            row.editor = {left, editorLineTop, editorWidth, editorWindowHeight};
            row.remove = {removeX, labelLineTop + (labelLineHeight - removeHeight) / 2, std::max(parameters.removeWidth, 1), removeHeight};
        }

        y += row.height;
        result.rows.push_back(row);
    }
    result.contentHeight = y + std::max(parameters.bottomPadding, 0);
    return result;
}
}
