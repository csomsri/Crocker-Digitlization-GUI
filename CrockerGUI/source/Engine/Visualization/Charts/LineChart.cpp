#include "Engine/Visualization/Charts/LegendLayout.hpp"
#include "Engine/Visualization/Charts/TickFormatter.hpp"
#include "Engine/Visualization/Charts/LineChart.hpp"

#include "ChartGeometry.hpp"
using crocker::engine::Primitive;

#include <algorithm>
#include <cmath>
#include <limits>
#include <string>
#include <utility>

namespace
{
    void BuildStrokeStrips(const std::vector<float> &pixelPoints,
                           const int viewport[4],
                           float softWidthPixels,
                           float coreWidthPixels,
                           std::vector<float> &outSoft,
                           std::vector<float> &outCore)
    {
        const std::size_t pointCount = pixelPoints.size() / 2;
        outSoft.clear();
        outCore.clear();
        if (pointCount < 2)
            return;

        const float softHalf = std::max(softWidthPixels * 0.5f, 0.5f);
        const float coreHalf = std::max(coreWidthPixels * 0.5f, 0.5f);

        // Precompute linear NDC transform: ndc = coord * scale + offset
        const float scaleX = 2.0f / static_cast<float>(viewport[2]);
        const float offsetX = -1.0f - static_cast<float>(viewport[0]) * scaleX;
        const float scaleY = 2.0f / static_cast<float>(viewport[3]);
        const float offsetY = -1.0f - static_cast<float>(viewport[1]) * scaleY;

        outSoft.resize(pointCount * 4);
        outCore.resize(pointCount * 4);

        const float *pts = pixelPoints.data();
        float *soft = outSoft.data();
        float *core = outCore.data();

        for (std::size_t index = 0; index < pointCount; ++index)
        {
            const std::size_t prev = index == 0 ? 0 : index - 1;
            const std::size_t next = index + 1 >= pointCount ? pointCount - 1 : index + 1;

            float dx = pts[next * 2] - pts[prev * 2];
            float dy = pts[next * 2 + 1] - pts[prev * 2 + 1];
            float lenSq = dx * dx + dy * dy;

            if (lenSq <= 1e-6f && index > 0)
            {
                dx = pts[index * 2] - pts[(index - 1) * 2];
                dy = pts[index * 2 + 1] - pts[(index - 1) * 2 + 1];
                lenSq = dx * dx + dy * dy;
            }

            float invLen = 1.0f;
            if (lenSq <= 1e-6f)
            {
                dx = 1.0f;
                dy = 0.0f;
            }
            else
            {
                invLen = 1.0f / std::sqrt(lenSq);
            }

            const float nx = -dy * invLen;
            const float ny = dx * invLen;
            const float x = pts[index * 2];
            const float y = pts[index * 2 + 1];

            const float sNx = nx * softHalf;
            const float sNy = ny * softHalf;
            const std::size_t outIdx = index * 4;
            soft[outIdx + 0] = (x + sNx) * scaleX + offsetX;
            soft[outIdx + 1] = (y + sNy) * scaleY + offsetY;
            soft[outIdx + 2] = (x - sNx) * scaleX + offsetX;
            soft[outIdx + 3] = (y - sNy) * scaleY + offsetY;

            const float cNx = nx * coreHalf;
            const float cNy = ny * coreHalf;
            core[outIdx + 0] = (x + cNx) * scaleX + offsetX;
            core[outIdx + 1] = (y + cNy) * scaleY + offsetY;
            core[outIdx + 2] = (x - cNx) * scaleX + offsetX;
            core[outIdx + 3] = (y - cNy) * scaleY + offsetY;
        }
    }

    void SmoothForDisplay(const std::vector<float> &input,
                          std::vector<float> &current,
                          std::vector<float> &next)
    {
        const std::size_t pointCount = input.size() / 2;
        current = input;
        if (pointCount < 5)
            return;

        next = current;
        constexpr float inv16 = 1.0f / 16.0f;
        for (int pass = 0; pass < 2; ++pass)
        {
            const float *src = current.data();
            float *dst = next.data();
            for (std::size_t index = 2; index + 2 < pointCount; ++index)
            {
                const std::size_t y = index * 2 + 1;
                dst[y] = (src[y - 4] + 4.0f * src[y - 2] + 6.0f * src[y] + 4.0f * src[y + 2] + src[y + 4]) * inv16;
            }
            current.swap(next);
        }
    }

    const std::vector<float> &BucketTrend(const std::vector<float> &pixelPoints,
                                          float plotWidth,
                                          std::vector<float> &outBucketed)
    {
        const std::size_t pointCount = pixelPoints.size() / 2;
        if (pointCount < 4)
            return pixelPoints;

        const std::size_t targetCount = std::clamp(
            static_cast<std::size_t>(plotWidth / 6.0f),
            std::size_t{90},
            std::size_t{320});
        if (pointCount <= targetCount)
            return pixelPoints;

        outBucketed.clear();
        outBucketed.reserve(targetCount * 2);
        const float *pts = pixelPoints.data();

        for (std::size_t bucket = 0; bucket < targetCount; ++bucket)
        {
            const std::size_t begin = bucket * pointCount / targetCount;
            const std::size_t end = std::max(begin + 1, (bucket + 1) * pointCount / targetCount);
            float sumX = 0.0f;
            float sumY = 0.0f;
            float weightSum = 0.0f;
            const float center = (static_cast<float>(begin) + static_cast<float>(end - 1)) * 0.5f;
            const float invRadius = 0.45f / std::max(1.0f, static_cast<float>(end - begin) * 0.5f);

            for (std::size_t index = begin; index < end; ++index)
            {
                const float weight = 1.0f - std::abs(static_cast<float>(index) - center) * invRadius;
                sumX += pts[index * 2] * weight;
                sumY += pts[index * 2 + 1] * weight;
                weightSum += weight;
            }
            const float invWeight = 1.0f / std::max(weightSum, 0.001f);
            outBucketed.push_back(sumX * invWeight);
            outBucketed.push_back(sumY * invWeight);
        }
        return outBucketed;
    }

    void SmoothPolyline(const std::vector<float> &pixelPoints, std::vector<float> &outSmoothed)
    {
        const std::size_t pointCount = pixelPoints.size() / 2;
        if (pointCount < 3)
        {
            outSmoothed = pixelPoints;
            return;
        }

        outSmoothed.clear();
        outSmoothed.reserve(pointCount * 10);
        const float *pts = pixelPoints.data();

        outSmoothed.push_back(pts[0]);
        outSmoothed.push_back(pts[1]);

        for (std::size_t index = 0; index + 1 < pointCount; ++index)
        {
            const std::size_t i0 = index == 0 ? 0 : index - 1;
            const std::size_t i1 = index;
            const std::size_t i2 = index + 1;
            const std::size_t i3 = std::min(index + 2, pointCount - 1);

            const float p0x = pts[i0 * 2], p0y = pts[i0 * 2 + 1];
            const float p1x = pts[i1 * 2], p1y = pts[i1 * 2 + 1];
            const float p2x = pts[i2 * 2], p2y = pts[i2 * 2 + 1];
            const float p3x = pts[i3 * 2], p3y = pts[i3 * 2 + 1];

            const float dx = p2x - p1x;
            const float dy = p2y - p1y;
            const float distance = std::sqrt(dx * dx + dy * dy);
            const int subdivisions = std::clamp(static_cast<int>(distance * (1.0f / 14.0f)), 5, 14);
            const float invSub = 1.0f / static_cast<float>(subdivisions);

            // Hoist Catmull-Rom polynomial coefficients (Horner's method -> vfmadd)
            const float ax = 0.5f * (-p0x + 3.0f * p1x - 3.0f * p2x + p3x);
            const float bx = 0.5f * (2.0f * p0x - 5.0f * p1x + 4.0f * p2x - p3x);
            const float cx = 0.5f * (-p0x + p2x);
            const float dx0 = p1x;

            const float ay = 0.5f * (-p0y + 3.0f * p1y - 3.0f * p2y + p3y);
            const float by = 0.5f * (2.0f * p0y - 5.0f * p1y + 4.0f * p2y - p3y);
            const float cy = 0.5f * (-p0y + p2y);
            const float dy0 = p1y;

            for (int step = 1; step <= subdivisions; ++step)
            {
                const float t = static_cast<float>(step) * invSub;
                const float x = ((ax * t + bx) * t + cx) * t + dx0;
                const float y = ((ay * t + by) * t + cy) * t + dy0;
                outSmoothed.push_back(x);
                outSmoothed.push_back(y);
            }
        }
    }

} // namespace

void LineChart::SetData(const DataTable &data)
{
    chart_geometry::Validate(data);
    table = data;

    if (table.rows.empty() || table.ColumnCount() == 0)
    {
        cachedMinX = cachedMinY = 0.0f;
        cachedMaxX = cachedMaxY = 1.0f;
        return;
    }

    const std::size_t columnCount = table.ColumnCount();
    const bool explicitX = columnCount >= 2;
    const std::size_t firstYColumn = explicitX ? 1 : 0;
    const std::size_t seriesCount = explicitX ? columnCount - 1 : 1;

    float minX = std::numeric_limits<float>::max();
    float maxX = std::numeric_limits<float>::lowest();
    float minY = std::numeric_limits<float>::max();
    float maxY = std::numeric_limits<float>::lowest();

    for (std::size_t i = 0; i < table.rows.size(); ++i)
    {
        const float x = explicitX ? table.rows[i][0] : static_cast<float>(i);
        minX = std::min(minX, x);
        maxX = std::max(maxX, x);
        for (std::size_t series = 0; series < seriesCount; ++series)
        {
            const float y = table.rows[i][firstYColumn + series];
            minY = std::min(minY, y);
            maxY = std::max(maxY, y);
        }
    }

    cachedMinX = minX;
    cachedMaxX = maxX;
    cachedMinY = minY;
    cachedMaxY = maxY;
}

void LineChart::Update(float dt) { (void)dt; }

void LineChart::Render(const ChartRect &area)
{
    if (table.rows.empty() || table.ColumnCount() == 0 || area.width <= 0.0f || area.height <= 0.0f)
        return;
    canvas.BeginFrame();

    const std::size_t columnCount = table.ColumnCount();
    const bool explicitX = columnCount >= 2;
    const std::size_t firstYColumn = explicitX ? 1 : 0;
    const std::size_t seriesCount = explicitX ? columnCount - 1 : 1;
    const std::size_t rowCount = table.rows.size();

    const float minX = cachedMinX;
    const float maxX = cachedMaxX;
    const float minY = cachedMinY;
    const float maxY = cachedMaxY;

    int viewport[4];
    canvas.ViewportArray(viewport);
    const bool legendInHeader = style.showLegend && seriesCount > 0 && title.empty();
    const auto plot = chart_geometry::InnerArea(area, style, !title.empty() || legendInHeader);

    const float invSpanX = (maxX != minX) ? (plot.right - plot.left) / (maxX - minX) : 0.0f;
    const float invSpanY = (maxY != minY) ? (plot.top - plot.bottom) / (maxY - minY) : 0.0f;
    const float ndcScaleX = 2.0f / static_cast<float>(viewport[2]);
    const float ndcOffsetX = -1.0f - static_cast<float>(viewport[0]) * ndcScaleX;
    const float ndcScaleY = 2.0f / static_cast<float>(viewport[3]);
    const float ndcOffsetY = -1.0f - static_cast<float>(viewport[1]) * ndcScaleY;

    const bool drawShadow = style.showLineShadow && style.shadowOpacity > 0.0f;
    const bool needNdcPoints = drawShadow || style.showPoints;

    if (style.showGrid)
    {
        const auto grid = chart_geometry::Grid(plot, viewport, style.gridDivisions);
        canvas.Draw(grid, Primitive::Lines,
                    style.gridColor.r, style.gridColor.g, style.gridColor.b, style.gridWidth);
    }
    if (style.showAxes)
    {
        const auto axes = chart_geometry::Axes(plot, viewport, plot.bottom);
        canvas.Draw(axes, Primitive::Lines,
                    style.axisColor.r, style.axisColor.g, style.axisColor.b, style.axisWidth);
    }

    const float baselineNdc = plot.bottom * ndcScaleY + ndcOffsetY;
    const float clampedShadowOpacity = std::clamp(style.shadowOpacity, 0.0f, 1.0f);

    for (std::size_t series = 0; series < seriesCount; ++series)
    {
        const ChartColor color = seriesCount == 1 || style.lineColors.empty()
                                     ? style.lineColor
                                     : style.lineColors[series % style.lineColors.size()];

        scratchPixels.resize(rowCount * 2);
        if (needNdcPoints)
            scratchPoints.resize(rowCount * 2);

        float *pixPtr = scratchPixels.data();
        float *ptPtr = needNdcPoints ? scratchPoints.data() : nullptr;

        for (std::size_t i = 0; i < rowCount; ++i)
        {
            const float x = explicitX ? table.rows[i][0] : static_cast<float>(i);
            const float y = table.rows[i][firstYColumn + series];
            const float px = plot.left + (x - minX) * invSpanX;
            const float py = plot.bottom + (y - minY) * invSpanY;
            pixPtr[i * 2] = px;
            pixPtr[i * 2 + 1] = py;
            if (ptPtr)
            {
                ptPtr[i * 2] = px * ndcScaleX + ndcOffsetX;
                ptPtr[i * 2 + 1] = py * ndcScaleY + ndcOffsetY;
            }
        }

        if (drawShadow)
        {
            scratchShadow.resize(rowCount * 4);
            float *shPtr = scratchShadow.data();
            for (std::size_t i = 0; i < rowCount; ++i)
            {
                const float nx = ptPtr[i * 2];
                const float ny = ptPtr[i * 2 + 1];
                shPtr[i * 4 + 0] = nx;
                shPtr[i * 4 + 1] = baselineNdc;
                shPtr[i * 4 + 2] = nx;
                shPtr[i * 4 + 3] = ny;
            }
            canvas.Draw(scratchShadow, Primitive::TriangleStrip,
                        color.r, color.g, color.b, 1.0f, clampedShadowOpacity);
        }

        const std::vector<float> *strokeInput = &scratchPixels;
        if (style.smoothLines)
        {
            const auto &bucketed = BucketTrend(scratchPixels, plot.right - plot.left, scratchBucketed);
            SmoothForDisplay(bucketed, scratchSmoothA, scratchSmoothB);
            SmoothPolyline(scratchSmoothA, scratchPolyline);
            strokeInput = &scratchPolyline;
        }

        BuildStrokeStrips(*strokeInput, viewport,
                          style.lineWidth + 4.4f, style.lineWidth,
                          scratchSoftStroke, scratchCoreStroke);

        canvas.Draw(scratchSoftStroke, Primitive::TriangleStrip,
                    color.r, color.g, color.b, 1.0f, 0.20f);
        canvas.Draw(scratchCoreStroke, Primitive::TriangleStrip,
                    color.r, color.g, color.b, 1.0f, 0.88f);

        if (style.showPoints)
        {
            canvas.Draw(scratchPoints, Primitive::Points,
                        color.r, color.g, color.b, style.pointRadius * 2.0f);
        }
    }

    if (style.showTickLabels)
    {
        const int divisions = std::max(style.gridDivisions, 1);
        const float invDiv = 1.0f / static_cast<float>(divisions);
        for (int tick = 0; tick <= divisions; ++tick)
        {
            const float amount = static_cast<float>(tick) * invDiv;
            const float x = plot.left + amount * (plot.right - plot.left);
            const float y = plot.bottom + amount * (plot.top - plot.bottom);
            canvas.DrawText(
                crocker::engine::TickFormatter::Format(minX + amount * (maxX - minX), maxX - minX),
                x, plot.bottom - style.tickLabelSize * 0.72f,
                style.tickLabelSize, false, style.textColor, 0.9f, style.fontPath);
            canvas.DrawText(
                crocker::engine::TickFormatter::Format(minY + amount * (maxY - minY), maxY - minY),
                plot.left - style.leftMargin * 0.43f, y,
                style.tickLabelSize, false, style.textColor, 0.9f, style.fontPath);
        }
    }

    if (style.showLegend && seriesCount > 0)
    {
        const float swatchWidth = std::max(22.0f, style.legendSize * 1.45f);
        constexpr float swatchGap = 12.0f;
        constexpr float slotGap = 24.0f;

        scratchLegendLabels.clear();
        scratchTextWidths.clear();
        scratchSlotWidths.clear();
        scratchLegendLabels.reserve(seriesCount);
        scratchTextWidths.reserve(seriesCount);
        scratchSlotWidths.reserve(seriesCount);

        for (std::size_t series = 0; series < seriesCount; ++series)
        {
            const std::size_t column = firstYColumn + series;
            std::string label = column < table.columnNames.size()
                                    ? table.columnNames[column]
                                    : "Series " + std::to_string(series + 1);
            const float textWidth = canvas.MeasureText(label, style.legendSize, style.fontPath);
            const float slotWidth = swatchWidth + swatchGap + textWidth + (series + 1 < seriesCount ? slotGap : 0.0f);
            scratchLegendLabels.push_back(std::move(label));
            scratchTextWidths.push_back(textWidth);
            scratchSlotWidths.push_back(slotWidth);
        }

        const crocker::engine::LegendLayout legend(scratchSlotWidths);
        const float totalWidth = legend.totalWidth;
        const float startX = std::max(
            plot.left,
            std::min(plot.right - totalWidth, area.x + area.width - style.plotPadding - totalWidth));
        const float legendY = legendInHeader
                                  ? area.y + area.height - style.titleMargin * 0.5f
                                  : std::min(area.y + area.height - style.plotPadding, plot.top + style.legendSize * 1.4f);

        scratchSwatch.resize(4);
        const float legendNdcY = legendY * ndcScaleY + ndcOffsetY;

        for (std::size_t series = 0; series < seriesCount; ++series)
        {
            const ChartColor color = seriesCount == 1 || style.lineColors.empty()
                                         ? style.lineColor
                                         : style.lineColors[series % style.lineColors.size()];
            const float swatchLeft = startX + legend.offsets[series];
            const float swatchRight = swatchLeft + swatchWidth;

            scratchSwatch[0] = swatchLeft * ndcScaleX + ndcOffsetX;
            scratchSwatch[1] = legendNdcY;
            scratchSwatch[2] = swatchRight * ndcScaleX + ndcOffsetX;
            scratchSwatch[3] = legendNdcY;

            canvas.Draw(scratchSwatch, Primitive::Lines,
                        color.r, color.g, color.b, style.lineWidth);

            const float labelLeft = swatchRight + swatchGap;
            canvas.DrawText(scratchLegendLabels[series],
                            labelLeft + scratchTextWidths[series] * 0.5f, legendY,
                            style.legendSize, false, style.textColor,
                            0.95f, style.fontPath);
        }
    }

    chart_geometry::DrawLabels(canvas, area, plot, viewport,
                               style, title, xAxisTitle, yAxisTitle);
    canvas.Flush();
}