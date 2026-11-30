#include "Engine/Visualization/Charts/TickFormatter.hpp"
#include "Engine/Visualization/Charts/BarChart.hpp"

#include "ChartGeometry.hpp"
using crocker::engine::Primitive;

#ifdef CROCKER_USE_CUDA
#include "Engine/Visualization/Cuda/BarChartCuda.cuh"
#include <cuda_runtime.h>
#endif

#include <algorithm>
#include <cmath>
// For Cuda implementation
#include <iomanip>
#include <limits>
#include <sstream>

void BarChart::SetData(const DataTable &data)
{
    chart_geometry::Validate(data);
    table = data;
}

void BarChart::SetValueRange(float minimum, float maximum)
{
    if (!std::isfinite(minimum) || !std::isfinite(maximum))
        return;
    if (minimum == maximum)
        maximum = minimum + 1.0f;
    rangeMinimum = std::min(minimum, maximum);
    rangeMaximum = std::max(minimum, maximum);
    hasValueRange = true;
}

void BarChart::ClearValueRange()
{
    hasValueRange = false;
}

void BarChart::Update(float dt) { (void)dt; }

void BarChart::Render(const ChartRect &area)
{
    if (table.rows.empty() || table.ColumnCount() == 0 || area.width <= 0.0f || area.height <= 0.0f)
        return;
    canvas.BeginFrame();

    const std::size_t valueColumn = table.ColumnCount() >= 2 ? 1 : 0;
    float minimum = hasValueRange ? rangeMinimum : 0.0f;
    float maximum = hasValueRange ? rangeMaximum : 0.0f;
    if (!hasValueRange)
    {
        for (const auto &row : table.rows)
        {
            minimum = std::min(minimum, row[valueColumn]);
            maximum = std::max(maximum, row[valueColumn]);
        }
    }
    if (minimum == maximum)
        maximum = minimum + 1.0f;

    int viewport[4];
    canvas.ViewportArray(viewport);
    const auto plot = chart_geometry::InnerArea(area, style, !title.empty());
    const float zeroY = plot.bottom + chart_geometry::Normalize(0.0f, minimum, maximum) * (plot.top - plot.bottom);
    const float slotWidth = (plot.right - plot.left) / static_cast<float>(table.rows.size());
    const float gap = std::min(slotWidth * 0.16f, 6.0f);
    const std::size_t numBars = table.rows.size();

#ifdef CROCKER_USE_CUDA
    if (numBars > cudaCapacity)
    {
        if (d_values)
            cudaFree(d_values);
        if (d_vertices)
            cudaFree(d_vertices);
        cudaMalloc(&d_values, numBars * sizeof(float));
        cudaMalloc(&d_vertices, numBars * 12 * sizeof(float));
        cudaCapacity = numBars;
    }

    h_values.resize(numBars);
    for (std::size_t i = 0; i < numBars; ++i)
    {
        h_values[i] = table.rows[i][valueColumn];
    }

    cudaMemcpy(d_values, h_values.data(), numBars * sizeof(float), cudaMemcpyHostToDevice);

    crocker::cuda::ViewportParams vp = {viewport[0], viewport[1], viewport[2], viewport[3]};
    crocker::cuda::GenerateBarVertices(
        d_values, d_vertices, numBars,
        plot.left, plot.bottom, plot.top,
        minimum, maximum, zeroY,
        slotWidth, gap, vp);

    h_vertices.resize(numBars * 12);
    cudaMemcpy(h_vertices.data(), d_vertices, numBars * 12 * sizeof(float), cudaMemcpyDeviceToHost);
#endif

#ifdef CROCKER_USE_CUDA
    static bool logged = false;
    if (!logged) { printf("[BarChart] Running CUDA path\n"); fflush(stdout); logged = true; }
#else
    static bool logged = false;
    if (!logged) { printf("[BarChart] Running CPU-only path (CROCKER_USE_CUDA not defined)\n"); fflush(stdout); logged = true; }
#endif

    if (style.showGrid)
    {
        const auto grid = chart_geometry::Grid(plot, viewport, style.gridDivisions);
        canvas.Draw(grid, Primitive::Lines,
                    style.gridColor.r, style.gridColor.g, style.gridColor.b, style.gridWidth);
    }
    if (style.showAxes)
    {
        const auto axes = chart_geometry::Axes(plot, viewport, zeroY);
        canvas.Draw(axes, Primitive::Lines,
                    style.axisColor.r, style.axisColor.g, style.axisColor.b, style.axisWidth);
    }

    // Reuse a single 12-float buffer instead of allocating N vectors per frame
    std::vector<float> barVertices(12);
    for (std::size_t i = 0; i < numBars; ++i)
    {
        const ChartColor color = style.lineColors.empty()
                                     ? style.barColor
                                     : style.lineColors[i % style.lineColors.size()];

#ifdef CROCKER_USE_CUDA
        std::copy_n(h_vertices.data() + (i * 12), 12, barVertices.data());
#else
        const float value = table.rows[i][valueColumn];
        const float norm = chart_geometry::Normalize(value, minimum, maximum);
        const float yTop = plot.bottom + norm * (plot.top - plot.bottom);
        const float x0 = plot.left + static_cast<float>(i) * slotWidth + gap * 0.5f;
        const float x1 = x0 + slotWidth - gap;
        const float y0 = std::min(zeroY, yTop);
        const float y1 = std::max(zeroY, yTop);

        const float nx0 = ((x0 - viewport[0]) / static_cast<float>(viewport[2])) * 2.0f - 1.0f;
        const float nx1 = ((x1 - viewport[0]) / static_cast<float>(viewport[2])) * 2.0f - 1.0f;
        const float ny0 = ((y0 - viewport[1]) / static_cast<float>(viewport[3])) * 2.0f - 1.0f;
        const float ny1 = ((y1 - viewport[1]) / static_cast<float>(viewport[3])) * 2.0f - 1.0f;

        barVertices = {
            nx0, ny0, nx1, ny0, nx1, ny1,
            nx0, ny0, nx1, ny1, nx0, ny1};
#endif

        canvas.Draw(barVertices, Primitive::Triangles,
                    color.r, color.g, color.b);
    }

    if (style.showTickLabels)
    {
        const int divisions = std::max(style.gridDivisions, 1);
        for (int tick = 0; tick <= divisions; ++tick)
        {
            const float amount = static_cast<float>(tick) / static_cast<float>(divisions);
            const float y = plot.bottom + amount * (plot.top - plot.bottom);
            canvas.DrawText(
                crocker::engine::TickFormatter::Format(minimum + amount * (maximum - minimum), maximum - minimum),
                plot.left - style.leftMargin * 0.43f, y,
                style.tickLabelSize, false, style.textColor, 0.9f, style.fontPath);
        }
    }
    chart_geometry::DrawLabels(canvas, area, plot, viewport,
                               style, title, xAxisTitle, yAxisTitle);
    canvas.Flush();
}

BarChart::~BarChart()
{
#ifdef CROCKER_USE_CUDA
    if (d_values)
        cudaFree(d_values);
    if (d_vertices)
        cudaFree(d_vertices);
#endif
}