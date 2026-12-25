#pragma once

#include "base/weak_ptr.h"

#include <QtCore/QObject>

class QPainter;

namespace Window {
class SessionController;
} // namespace Window

namespace XGram {

void ConfirmAccountLogout(
	not_null<Window::SessionController*> controller,
	std::vector<uint64> ids,
	Fn<void()> done);

void PaintSelectionRing(QPainter &p, QRectF avatar, float64 shown);

class SelectionDrag final : public QObject {
public:
	SelectionDrag(
		not_null<QWidget*> scope,
		Fn<uint64(QPoint)> rowAt,
		Fn<bool()> enabled,
		Fn<bool(uint64)> checked,
		Fn<void(uint64, bool)> check);
	void watch(not_null<QWidget*> row);

private:
	bool eventFilter(QObject *watched, QEvent *event) override;
	void move(QPoint position);
	void reset();

	const not_null<QWidget*> _scope;
	Fn<uint64(QPoint)> _rowAt;
	Fn<bool()> _enabled;
	Fn<bool(uint64)> _checked;
	Fn<void(uint64, bool)> _check;
	std::optional<QPoint> _last;
	uint64 _lastRow = 0;
	bool _value = false;
};

} // namespace XGram
