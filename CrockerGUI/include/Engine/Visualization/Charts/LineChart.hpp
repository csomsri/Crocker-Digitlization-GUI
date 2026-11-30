#pragma once

#include <string>
#include <vector>

#include "Engine/Visualization/Charts/Chart.hpp"

class LineChart : public Chart {
public:
    ~LineChart() override = default;

    LineChart() = default;
    LineChart(const LineChart&) = delete;
    LineChart& operator=(const LineChart&) = delete;

    void SetData(const DataTable& data) override;
    void Update(float dt) override;
    void Render(const ChartRect& area) override;

private:
    DataTable table;

    // Cached data to eliminate redundant rescan of data
    float cachedMinX = 0.0f;
    float cachedMaxX = 1.0f;
    float cachedMinY = 0.0f;
    float cachedMaxY = 1.0f;

    // Reusable scratch buffers
    std::vector<float> scratchPixels;
    std::vector<float> scratchPoints;
    std::vector<float> scratchShadow;
    std::vector<float> scratchBucketed;
    std::vector<float> scratchSmoothA;
    std::vector<float> scratchSmoothB;
    std::vector<float> scratchPolyline;
    std::vector<float> scratchSoftStroke;
    std::vector<float> scratchCoreStroke;
    std::vector<float> scratchSwatch;
    std::vector<std::string> scratchLegendLabels;
    std::vector<float> scratchTextWidths;
    std::vector<float> scratchSlotWidths;
};