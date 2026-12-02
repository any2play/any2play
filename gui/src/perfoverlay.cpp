// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#include "perfoverlay.h"

#include <QDebug>
#include <QFontDatabase>
#include <QFontMetrics>
#include <QImage>
#include <QPainter>
#include <QStringList>

namespace {

constexpr int font_pixel_size = 15;
constexpr int padding = 12;
constexpr float margin = 16.0f;

}

bool PerfOverlay::update(pl_gpu gpu, const QString &text)
{
    if (!gpu)
        return false;
    if (tex && text == current_text)
        return true;

    QFont font = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    font.setPixelSize(font_pixel_size);
    const QFontMetrics metrics(font);
    const QStringList lines = text.split(QLatin1Char('\n'));
    int text_width = 0;
    for (const QString &line : lines)
        text_width = qMax(text_width, metrics.horizontalAdvance(line));
    const int width = text_width + 2 * padding;
    const int height = int(lines.size()) * metrics.lineSpacing() + 2 * padding;

    QImage image(width, height, QImage::Format_RGBA8888);
    image.fill(QColor(8, 12, 22, 190));
    {
        QPainter painter(&image);
        painter.setFont(font);
        painter.setPen(QColor(230, 237, 247));
        int y = padding + metrics.ascent();
        for (const QString &line : lines) {
            painter.drawText(padding, y, line);
            y += metrics.lineSpacing();
        }
    }

    const struct pl_tex_params params = {
        .w = width,
        .h = height,
        .format = pl_find_named_fmt(gpu, "rgba8"),
        .sampleable = true,
        .host_writable = true,
    };
    const bool first_texture = !tex;
    if (!params.format || !pl_tex_recreate(gpu, &tex, &params))
        return false;
    if (first_texture)
        qInfo().noquote() << QStringLiteral("[any2play] performance panel created (%1x%2)").arg(width).arg(height);
    const struct pl_tex_transfer_params transfer = {
        .tex = tex,
        .row_pitch = static_cast<size_t>(image.bytesPerLine()),
        .ptr = const_cast<uchar *>(image.constBits()),
    };
    if (!pl_tex_upload(gpu, &transfer))
        return false;

    current_text = text;
    part = {};
    part.src = { 0.0f, 0.0f, float(width), float(height) };
    part.dst = { margin, margin, margin + float(width), margin + float(height) };
    overlay_desc = {};
    overlay_desc.tex = tex;
    overlay_desc.mode = PL_OVERLAY_NORMAL;
    overlay_desc.coords = PL_OVERLAY_COORDS_DST_FRAME;
    overlay_desc.repr = pl_color_repr_rgb;
    overlay_desc.repr.alpha = PL_ALPHA_INDEPENDENT;
    overlay_desc.color = pl_color_space_srgb;
    overlay_desc.parts = &part;
    overlay_desc.num_parts = 1;
    return true;
}

void PerfOverlay::destroy(pl_gpu gpu)
{
    if (gpu)
        pl_tex_destroy(gpu, &tex);
    tex = nullptr;
    current_text.clear();
}
