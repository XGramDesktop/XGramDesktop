#pragma once

#include "ui/abstract_button.h"
#include "ui/painter.h"
#include "ui/widgets/buttons.h"
#include "ui/wrap/padding_wrap.h"
#include "styles/style_menu_icons.h"
#include <QtGui/QPainterPath>

namespace XGram::UiTools {

inline QString Time(int ms) {
	return QString::number(ms / 60000) + QChar(':')
		+ QString::number(ms / 1000 % 60).rightJustified(2, QChar('0'));
}

inline Ui::AbstractButton *Circle(
		not_null<Ui::RpWidget*> parent,
		const QString &title,
		Fn<void(QPainter&, QRect)> paint) {
	const auto result = Ui::CreateChild<Ui::AbstractButton>(parent);
	const auto side = style::ConvertScale(38);
	result->resize(side, side);
	result->setPointerCursor(true);
	result->setFocusPolicy(Qt::StrongFocus);
	result->setToolTip(title);
	result->setAccessibleName(title);
	result->paintRequest() | rpl::on_next([=] {
		auto p = QPainter(result);
		auto hq = PainterHighQualityEnabler(p);
		if (result->isDisabled() || !result->isEnabled()) {
			p.setOpacity(0.45);
		}
		p.setPen(Qt::NoPen);
		if (result->isOver() || result->isDown() || result->hasFocus()) {
			p.setBrush(st::windowBgOver);
			p.drawEllipse(result->rect());
		}
		paint(p, result->rect());
	}, result->lifetime());
	return result;
}

inline Ui::AbstractButton *Icon(
		not_null<Ui::RpWidget*> parent,
		const QString &title,
		const style::icon &icon) {
	return Circle(parent, title, [&icon](QPainter &p, QRect rect) {
		icon.paintInCenter(p, rect);
	});
}

inline Ui::AbstractButton *Play(
		not_null<Ui::RpWidget*> parent,
		const QString &title,
		Fn<bool()> playing) {
	return Circle(parent, title, [=](QPainter &p, QRect rect) {
		const auto fg = st::windowActiveTextFg;
		p.setBrush(fg);
		p.drawEllipse(rect);
		p.translate(rect.width() / 2., rect.height() / 2.);
		p.scale(rect.width() / 38., rect.height() / 38.);
		p.setBrush(st::windowBg);
		if (playing()) {
			p.drawRoundedRect(QRectF(-6, -7, 4, 14), 1, 1);
			p.drawRoundedRect(QRectF(2, -7, 4, 14), 1, 1);
		} else {
			auto path = QPainterPath();
			path.moveTo(-4.5, -8.);
			path.lineTo(8.5, 0.);
			path.lineTo(-4.5, 8.);
			path.closeSubpath();
			p.drawPath(path);
		}
	});
}

}
