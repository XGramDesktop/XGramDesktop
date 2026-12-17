#pragma once

#include "base/weak_ptr.h"

#include <QtCore/QObject>

class QPainter;

namespace Main {
class Session;
} // namespace Main

namespace Window {
class SessionController;
} // namespace Window

namespace XGram {

enum class ChatAction { Read, Archive, Delete };

struct ChatTarget {
	base::weak_ptr<Main::Session> session;
	uint64 peerId;
};

void ApplyChatAction(
	not_null<Window::SessionController*> controller,
	ChatAction action,
	std::vector<uint64> ids,
	Fn<void()> done);
void ApplyChatAction(
	not_null<Window::SessionController*> controller,
	ChatAction action,
	std::vector<ChatTarget> targets,
	Fn<void()> done);
void ConfirmAccountLogout(
	not_null<Window::SessionController*> controller,
	std::vector<uint64> ids,
	Fn<void()> done);

void PaintSelectionRing(QPainter &p, QRectF avatar, float64 shown);
[[nodiscard]] int ChatSelectionOffset(float64 shown);
void PaintChatSelectionCheck(
	QPainter &p,
	int width,
	int height,
	int offset,
	float64 shown,
	float64 checked);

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
