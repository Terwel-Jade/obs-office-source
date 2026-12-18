#include "render/text-overlay.hpp"

#include <QColor>
#include <QFont>
#include <QFontMetricsF>
#include <QImage>
#include <QPainter>
#include <QString>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace oos {

std::vector<TextOverlay> overlays_from_settings(obs_data_t *settings)
{
	std::vector<TextOverlay> out;
	obs_data_array_t *arr = obs_data_get_array(settings, "overlays");
	const size_t n = obs_data_array_count(arr);
	for (size_t i = 0; i < n; ++i) {
		obs_data_t *d = obs_data_array_item(arr, i);
		TextOverlay o;
		o.page = (int)obs_data_get_int(d, "page");
		o.text = obs_data_get_string(d, "text");
		if (const char *f = obs_data_get_string(d, "font"); f && *f)
			o.font = f;
		o.size = (int)std::clamp<long long>(obs_data_get_int(d, "size"), 6, 600);
		o.bold = obs_data_get_bool(d, "bold");
		o.italic = obs_data_get_bool(d, "italic");
		o.underline = obs_data_get_bool(d, "underline");
		o.color = (uint32_t)obs_data_get_int(d, "color");
		o.background = obs_data_get_bool(d, "background");
		o.bg_color = (uint32_t)obs_data_get_int(d, "bg_color");
		o.x = std::clamp(obs_data_get_double(d, "x"), -1.0, 2.0);
		o.y = std::clamp(obs_data_get_double(d, "y"), -1.0, 2.0);
		o.visible = !obs_data_has_user_value(d, "visible") || obs_data_get_bool(d, "visible");
		out.push_back(std::move(o));
		obs_data_release(d);
	}
	obs_data_array_release(arr);
	return out;
}

void overlays_to_settings(obs_data_t *settings, const std::vector<TextOverlay> &overlays)
{
	obs_data_array_t *arr = obs_data_array_create();
	for (const TextOverlay &o : overlays) {
		obs_data_t *d = obs_data_create();
		obs_data_set_int(d, "page", o.page);
		obs_data_set_string(d, "text", o.text.c_str());
		obs_data_set_string(d, "font", o.font.c_str());
		obs_data_set_int(d, "size", o.size);
		obs_data_set_bool(d, "bold", o.bold);
		obs_data_set_bool(d, "italic", o.italic);
		obs_data_set_bool(d, "underline", o.underline);
		obs_data_set_int(d, "color", o.color);
		obs_data_set_bool(d, "background", o.background);
		obs_data_set_int(d, "bg_color", o.bg_color);
		obs_data_set_double(d, "x", o.x);
		obs_data_set_double(d, "y", o.y);
		obs_data_set_bool(d, "visible", o.visible);
		obs_data_array_push_back(arr, d);
		obs_data_release(d);
	}
	obs_data_set_array(settings, "overlays", arr);
	obs_data_array_release(arr);
}

bool rasterize_overlay(const TextOverlay &o, uint32_t canvas_h, PageImage &out)
{
	if (o.text.empty() || canvas_h == 0)
		return false;
	const double scale = canvas_h / 1080.0;

	QFont font(QString::fromStdString(o.font));
	font.setPixelSize(std::max(1, (int)std::lround(o.size * scale)));
	font.setBold(o.bold);
	font.setItalic(o.italic);
	font.setUnderline(o.underline);
	font.setStyleStrategy(QFont::PreferAntialias);

	const QString text = QString::fromStdString(o.text);
	const QFontMetricsF fm(font);
	const QRectF bounds = fm.boundingRect(QRectF(0, 0, 100000, 100000), Qt::AlignLeft | Qt::AlignTop, text);
	const double pad = o.background ? std::max(4.0, font.pixelSize() * 0.25) : 2.0;
	const int w = std::max(1, (int)std::ceil(bounds.width() + 2 * pad));
	const int h = std::max(1, (int)std::ceil(bounds.height() + 2 * pad));
	if ((long long)w * h > 8192LL * 8192LL)
		return false;

	QImage img(w, h, QImage::Format_ARGB32_Premultiplied); // BGRA bytes on little-endian
	img.fill(Qt::transparent);
	{
		QPainter p(&img);
		p.setRenderHint(QPainter::Antialiasing);
		p.setRenderHint(QPainter::TextAntialiasing);
		if (o.background)
			p.fillRect(QRectF(0, 0, w, h), QColor::fromRgba(o.bg_color));
		p.setFont(font);
		p.setPen(QColor::fromRgba(o.color));
		p.drawText(QRectF(pad, pad, bounds.width() + 1, bounds.height() + 1), Qt::AlignLeft | Qt::AlignTop, text);
	}

	out.width = (uint32_t)w;
	out.height = (uint32_t)h;
	out.bgra.resize((size_t)w * h * 4);
	for (int y = 0; y < h; ++y)
		std::memcpy(out.bgra.data() + (size_t)y * w * 4, img.constScanLine(y), (size_t)w * 4);
	return true;
}

} // namespace oos
