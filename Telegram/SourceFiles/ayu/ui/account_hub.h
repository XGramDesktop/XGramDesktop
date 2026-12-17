#pragma once

#include "ui/rp_widget.h"

namespace Ui {
class ElasticScroll;
} // namespace Ui

namespace Window {
class SessionController;
} // namespace Window

namespace XGram {

enum class ChatAction;

[[nodiscard]] bool AccountHubShown();
[[nodiscard]] rpl::producer<bool> AccountHubShownValue();
void SetAccountHubShown(bool shown);

class AccountHubList;

class AccountHub final : public Ui::RpWidget {
public:
	AccountHub(QWidget *parent, not_null<Window::SessionController*> controller);
	void setQuery(QString query);
	[[nodiscard]] QString query() const;
	void openFirst();
	[[nodiscard]] bool selecting() const;
	[[nodiscard]] int selectedCount() const;
	[[nodiscard]] rpl::producer<bool> selectingValue() const;
	[[nodiscard]] rpl::producer<int> selectedCountValue() const;
	void clearSelection();
	void applyChatAction(ChatAction action);

protected:
	void resizeEvent(QResizeEvent *event) override;

private:
	Ui::ElasticScroll *_scroll = nullptr;
	AccountHubList *_list = nullptr;
};

} // namespace XGram
