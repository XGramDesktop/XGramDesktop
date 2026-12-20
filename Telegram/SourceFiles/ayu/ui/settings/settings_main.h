// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "settings/settings_common.h"
#include "settings/settings_common_session.h"

namespace Window {
class Controller;
class SessionController;
} // namespace Window

namespace Settings {

class AyuMain : public Section<AyuMain> {
public:
	AyuMain(QWidget *parent, not_null<Window::SessionController*> controller);

	[[nodiscard]] rpl::producer<QString> title() override;
	[[nodiscard]] base::weak_qptr<Ui::RpWidget> createPinnedToTop(
		not_null<QWidget*> parent) override;
	void setInnerFocus() override;
	void sectionSaveState(std::any &state) override;
	void sectionRestoreState(const std::any &state) override;

private:
	void setupContent();

	QPointer<Ui::InputField> _search;
	Ui::VerticalLayout *_results = nullptr;
	QPointer<Ui::SettingsButton> _firstResult;
	rpl::variable<QString> _query;

};

[[nodiscard]] Type AyuMainId();

} // namespace Settings
