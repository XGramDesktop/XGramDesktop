#pragma once

#include "ui/rp_widget.h"

namespace Ui {
class ElasticScroll;
} // namespace Ui

namespace Window {
class SessionController;
} // namespace Window

namespace XGram {

[[nodiscard]] bool AccountHubShown();
[[nodiscard]] rpl::producer<bool> AccountHubShownValue();
void SetAccountHubShown(bool shown);

class AccountHubList;

class AccountHub final : public Ui::RpWidget {
public:
	AccountHub(
		not_null<Ui::RpWidget*> parent,
		not_null<Ui::RpWidget*> header,
		not_null<Window::SessionController*> controller,
		Fn<void()> modeChanged);
	void setQuery(QString query);
	[[nodiscard]] QString query() const;
	void submit();
	[[nodiscard]] bool selecting() const;
	void clearSelection();
	void showMenu();
	bool toggleChatByKey(Qt::KeyboardModifiers modifiers);
	bool processKeyDispatch(QKeyEvent *event);

protected:
	void resizeEvent(QResizeEvent *event) override;

private:
	Ui::ElasticScroll *_scroll = nullptr;
	AccountHubList *_list = nullptr;
};

} // namespace XGram
