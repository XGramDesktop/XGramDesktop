#include "ayu/ui/batch_actions.h"

#include "ayu/ui/xgram_feature_text.h"
#include "apiwrap.h"
#include "base/weak_ptr.h"
#include "core/application.h"
#include "data/data_histories.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "history/history.h"
#include "main/main_account.h"
#include "main/main_domain.h"
#include "main/main_session.h"
#include "styles/style_dialogs.h"
#include "styles/style_layers.h"
#include "ui/boxes/confirm_box.h"
#include "ui/painter.h"
#include "window/window_peer_menu.h"
#include "window/window_session_controller.h"

#include <QtGui/QMouseEvent>
#include <QtWidgets/QWidget>

namespace XGram {
namespace {

[[nodiscard]] bool CanDeleteForBoth(not_null<PeerData*> peer) {
	return !peer->session().frozen()
		&& peer->isUser()
		&& peer->canRevokeFullHistory();
}

[[nodiscard]] PeerData *ResolveChatTarget(const ChatTarget &target) {
	const auto session = target.session.get();
	return session ? session->data().peerLoaded(PeerId(target.peerId)) : nullptr;
}

} // namespace

void ConfirmAccountLogout(
		not_null<Window::SessionController*> controller,
		std::vector<uint64> ids,
		Fn<void()> done) {
	const auto action = FeatureText(u"Log out selected accounts"_q, u"Выйти из выбранных"_q);
	controller->show(Ui::MakeConfirmBox({
		.text = rpl::single(FeatureText(
			u"Log out %1 selected accounts on this device?"_q,
			u"Выйти из выбранных аккаунтов (%1) на этом устройстве?"_q).arg(ids.size())),
		.confirmed = [ids = std::move(ids), done = std::move(done)]() mutable {
			done();
			auto &domain = Core::App().domain();
			if (const auto active = domain.active().maybeSession()) {
				std::stable_partition(ids.begin(), ids.end(), [&](uint64 id) {
					return id != active->uniqueId();
				});
			}
			for (const auto id : ids) {
				const auto accounts = domain.orderedAccounts();
				const auto found = std::ranges::find_if(accounts, [&](const auto account) {
					const auto session = account->maybeSession();
					return session && session->uniqueId() == id;
				});
				if (found != accounts.end()) {
					Core::App().logoutWithChecks((*found).get());
				}
			}
		},
		.confirmText = rpl::single(action),
		.confirmStyle = &st::attentionBoxButton,
	}));
}

void ApplyChatAction(
		not_null<Window::SessionController*> controller,
		ChatAction action,
		std::vector<uint64> ids,
		Fn<void()> done) {
	if (ids.empty()) {
		return;
	}
	if (action == ChatAction::Delete && controller->showFrozenError()) {
		return;
	}
	const auto session = base::make_weak(&controller->session());
	auto targets = std::vector<ChatTarget>();
	targets.reserve(ids.size());
	for (const auto id : ids) {
		targets.push_back({ session, id });
	}
	ApplyChatAction(controller, action, std::move(targets), std::move(done));
}

void ApplyChatAction(
		not_null<Window::SessionController*> controller,
		ChatAction action,
		std::vector<ChatTarget> targets,
		Fn<void()> done) {
	if (targets.empty()) {
		return;
	}
	if (action != ChatAction::Delete) {
		for (const auto &target : targets) {
			const auto peer = ResolveChatTarget(target);
			if (!peer) {
				continue;
			}
			auto &session = peer->session();
			const auto history = session.data().history(peer);
			if (action == ChatAction::Read) {
				session.data().histories().readInbox(history);
			} else if (!history->folder() && Window::CanArchive(history, peer)) {
				session.api().toggleHistoryArchived(history, true, nullptr);
			}
		}
		done();
		return;
	}
	const auto count = targets.size();
	auto eligible = std::move(targets);
	std::erase_if(eligible, [](const ChatTarget &target) {
		const auto peer = ResolveChatTarget(target);
		return !peer || !CanDeleteForBoth(peer);
	});
	if (eligible.empty()) {
		controller->showToast(FeatureText(
			u"Telegram does not allow deleting these chats for both sides."_q,
			u"Telegram не разрешает удалить выбранные чаты у обеих сторон."_q));
		return;
	}
	const auto weak = base::make_weak(controller.get());
	controller->show(Ui::MakeConfirmBox({
		.text = rpl::single(FeatureText(
			u"Delete %1 of %2 selected chats for both sides?"_q,
			u"Удалить у обеих сторон %1 из %2 выбранных чатов?"_q)
			.arg(eligible.size()).arg(count)),
		.confirmed = [weak, eligible = std::move(eligible), done = std::move(done)] {
			if (!weak) {
				return;
			}
			done();
			for (const auto &target : eligible) {
				if (const auto peer = ResolveChatTarget(target);
					peer && CanDeleteForBoth(peer)) {
					peer->session().api().deleteConversation(peer, true);
				}
			}
		},
		.confirmText = rpl::single(FeatureText(u"Delete for both"_q, u"Удалить у обоих"_q)),
		.confirmStyle = &st::attentionBoxButton,
	}));
}

int ChatSelectionOffset(float64 shown) {
	const auto gutter = st::dialogsUnreadHeight
		+ 2 * st::defaultDialogRow.padding.left();
	return anim::interpolate(0, gutter, shown);
}

void PaintChatSelectionCheck(
		QPainter &p,
		int width,
		int height,
		int offset,
		float64 shown,
		float64 checked) {
	if (shown <= 0.) {
		return;
	}
	p.save();
	{
		auto hq = PainterHighQualityEnabler(p);
		const auto diameter = st::dialogsUnreadHeight;
		const auto circle = QRectF(style::rtlrect(
			(offset - diameter) / 2,
			(height - diameter) / 2,
			diameter, diameter, width));
		auto fill = st::windowBgActive->c;
		fill.setAlphaF(checked);
		p.setOpacity(shown);
		p.setPen(QPen(anim::color(
			st::windowSubTextFg, st::windowBgActive, checked),
			st::lineWidth));
		p.setBrush(fill);
		p.drawEllipse(circle);
		p.setOpacity(shown * checked);
		auto check = QPainterPath();
		check.moveTo(circle.left() + diameter * .26, circle.top() + diameter * .52);
		check.lineTo(circle.left() + diameter * .43, circle.top() + diameter * .69);
		check.lineTo(circle.left() + diameter * .75, circle.top() + diameter * .34);
		p.setPen(QPen(st::windowFgActive->c, st::lineWidth * 1.6,
			Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
		p.drawPath(check);
	}
	p.restore();
}

void PaintSelectionRing(QPainter &p, QRectF avatar, float64 shown) {
	if (shown <= 0.) {
		return;
	}
	auto hq = PainterHighQualityEnabler(p);
	const auto gap = st::lineWidth * (1. + 2. * shown);
	auto color = st::windowBgActive->c;
	color.setAlphaF(shown);
	auto pen = QPen(color, st::lineWidth * 2.);
	p.setPen(pen);
	p.setBrush(Qt::NoBrush);
	p.drawEllipse(avatar.adjusted(-gap, -gap, gap, gap));
}

SelectionDrag::SelectionDrag(
	not_null<QWidget*> scope,
	Fn<uint64(QPoint)> rowAt,
	Fn<bool()> enabled,
	Fn<bool(uint64)> checked,
	Fn<void(uint64, bool)> check)
: QObject(scope.get())
, _scope(scope)
, _rowAt(std::move(rowAt))
, _enabled(std::move(enabled))
, _checked(std::move(checked))
, _check(std::move(check)) {
	watch(scope);
}

void SelectionDrag::watch(not_null<QWidget*> row) {
	row->installEventFilter(this);
}

bool SelectionDrag::eventFilter(QObject *watched, QEvent *event) {
	if (watched == _scope.get() && event->type() == QEvent::UngrabMouse) {
		_last.reset();
		_lastRow = 0;
		return false;
	}
	if (watched == _scope.get() && event->type() == QEvent::Hide) {
		reset();
		return false;
	}
	if (!_enabled()) {
		if (_last) {
			reset();
		}
		return false;
	}
	switch (event->type()) {
	case QEvent::MouseButtonPress:
	case QEvent::MouseButtonDblClick: {
		const auto mouse = static_cast<QMouseEvent*>(event);
		if (mouse->button() == Qt::LeftButton) {
			const auto id = _rowAt(mouse->globalPos());
			if (id) {
				_last = mouse->globalPos();
				_lastRow = id;
				_value = !_checked(id);
				_check(id, _value);
				_scope->grabMouse();
			}
			return true;
		}
	} break;
	case QEvent::MouseMove:
		if (_last) {
			const auto mouse = static_cast<QMouseEvent*>(event);
			if (mouse->buttons() & Qt::LeftButton) {
				move(mouse->globalPos());
			} else {
				reset();
			}
			return true;
		}
		break;
	case QEvent::MouseButtonRelease:
		if (_last && static_cast<QMouseEvent*>(event)->button() == Qt::LeftButton) {
			reset();
			return true;
		}
		break;
	default: break;
	}
	return false;
}

void SelectionDrag::move(QPoint position) {
	const auto delta = position - *_last;
	const auto step = style::ConvertScale(12);
	const auto steps = std::max(1, (delta.manhattanLength() + step - 1) / step);
	for (auto i = 1; i <= steps; ++i) {
		const auto id = _rowAt(*_last + delta * (double(i) / steps));
		if (id && id != _lastRow) {
			_lastRow = id;
			_check(id, _value);
		}
	}
	_last = position;
}

void SelectionDrag::reset() {
	_last.reset();
	_lastRow = 0;
	if (QWidget::mouseGrabber() == _scope.get()) {
		_scope->releaseMouse();
	}
}

} // namespace XGram
