// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/ui/settings/settings_main.h"

#include "lang_auto.h"
#include "ayu/ui/settings/settings_appearance.h"
#include "ayu/ui/settings/settings_ayu.h"
#include "ayu/ui/settings/settings_chats.h"
#include "ayu/ui/settings/settings_filters.h"
#include "ayu/ui/settings/settings_general.h"
#include "ayu/ui/settings/settings_other.h"
#include "ayu/ui/ayu_logo.h"
#include "base/event_filter.h"
#include "data/data_chat_participant_status.h"
#include "main/main_session.h"
#include "settings/sections/settings_main.h"
#include "settings/settings_builder.h"
#include "settings/settings_common.h"
#include "settings/settings_key_navigation.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/fields/input_field.h"
#include "ui/widgets/labels.h"
#include "ui/wrap/slide_wrap.h"
#include "ui/wrap/vertical_layout.h"
#include "ui/painter.h"
#include "ui/vertical_list.h"
#include "window/window_session_controller.h"
#include "window/window_session_controller_link_info.h"

#include "styles/style_ayu_settings.h"
#include "styles/style_layers.h"
#include "styles/style_menu_icons.h"
#include "styles/style_settings.h"

#include <QDesktopServices>
#include <QtCore/QRegularExpression>
#include <QtGui/QKeyEvent>

namespace Settings {

using namespace Builder;

namespace {

struct Category {
	Type section;
	const style::icon *icon;
};

[[nodiscard]] auto Categories() {
	return std::array{
		Category{ AyuGhost::Id(), &st::menuIconGroupReactions },
		Category{ AyuFilters::Id(), &st::menuIconTagFilter },
		Category{ AyuGeneral::Id(), &st::menuIconShowAll },
		Category{ AyuAppearance::Id(), &st::menuIconPalette },
		Category{ AyuChats::Id(), &st::menuIconChatBubble },
		Category{ AyuOther::Id(), &st::menuIconFave },
	};
}

struct Feature {
	Type section;
	QString id;
	QString title;
	QString location;
	QStringList terms;
	const style::icon *icon;
};

[[nodiscard]] QString FeatureLocation(const QString &id) {
	if (id.endsWith(u"InTray"_q)) {
		return tr::ayu_TrayElementsHeader(tr::now);
	} else if (id.endsWith(u"InDrawer"_q)) {
		return tr::ayu_DrawerElementsHeader(tr::now);
	}
	return {};
}

[[nodiscard]] std::vector<Feature> IndexFeatures(
		not_null<Main::Session*> session) {
	static const auto split = QRegularExpression(u"(?<=[a-z])(?=[A-Z])"_q);
	const auto &registry = SearchRegistry::Instance();
	auto result = std::vector<Feature>();
	for (const auto &[section, icon] : Categories()) {
		const auto builder = registry.builder(section.get());
		if (!builder) {
			continue;
		}
		for (const auto &entry : builder->index(session)) {
			const auto name = entry.id.section('/', 1, 1).replace(split, u" "_q);
			const auto location = FeatureLocation(entry.id);
			const auto terms = SearchWords(entry.title
				+ ' ' + location
				+ ' ' + entry.keywords.join(' ')
				+ ' ' + name);
			result.push_back({
				section,
				entry.id,
				entry.title,
				location,
				terms,
				entry.icon.icon ? entry.icon.icon : icon,
			});
		}
	}
	return result;
}

void BuildLogo(SectionBuilder &builder) {
	builder.add([](const WidgetContext &ctx) -> SectionBuilder::WidgetToAdd {
		auto logo = object_ptr<Ui::RpWidget>(ctx.container);
		const auto logoRaw = logo.data();
		logoRaw->resize(
			st::settingsCloudPasswordIconSize,
			st::settingsCloudPasswordIconSize);
		logoRaw->setNaturalWidth(st::settingsCloudPasswordIconSize);
		logoRaw->paintRequest(
		) | rpl::on_next([=] {
			auto p = QPainter(logoRaw);
			const auto image = AyuAssets::currentAppLogoPad();
			if (!image.isNull()) {
				const auto size = st::settingsCloudPasswordIconSize;
				const auto scaled = image.scaled(
					size * style::DevicePixelRatio(),
					size * style::DevicePixelRatio(),
					Qt::KeepAspectRatio,
					Qt::SmoothTransformation);
				p.drawImage(QRect(0, 0, size, size), scaled);
			}
		}, logoRaw->lifetime());
		return { .widget = std::move(logo), .align = style::al_top };
	});
}

void BuildIntro(SectionBuilder &builder) {
	builder.add([](const WidgetContext &ctx) -> SectionBuilder::WidgetToAdd {
		return {
			.widget = object_ptr<Ui::FlatLabel>(
				ctx.container,
				rpl::single(u"XGram Desktop"_q),
				st::boxTitle),
			.align = style::al_top,
		};
	});

	builder.addSkip();

	builder.add([](const WidgetContext &ctx) -> SectionBuilder::WidgetToAdd {
		return {
			.widget = object_ptr<Ui::FlatLabel>(
				ctx.container,
				tr::ayu_SettingsDescription(),
				st::centeredBoxLabel),
			.align = style::al_top,
		};
	});
}

void BuildCategories(SectionBuilder &builder) {
	builder.addSkip();
	builder.addSkip();
	builder.addDivider();
	builder.addSkip();

	builder.addSubsectionTitle(tr::ayu_CategoriesHeader());

	const auto &registry = SearchRegistry::Instance();
	for (const auto &[section, icon] : Categories()) {
		builder.addSectionButton({
			.title = rpl::single(registry.sectionTitle(section)),
			.targetSection = section,
			.icon = { icon },
		});
	}
}

void BuildLinks(SectionBuilder &builder) {
	builder.addSkip();
	builder.addDivider();
	builder.addSkip();

	builder.addSubsectionTitle(tr::ayu_LinksHeader());

	const auto controller = builder.controller();
	builder.addButton({
		.id = u"ayu/channel"_q,
		.title = tr::ayu_LinksChannel(),
		.icon = { &st::menuIconChannel },
		.label = rpl::single(u"@tomatuvorsov"_q),
		.onClick = [=] {
			controller->showPeerByLink(Window::PeerByLinkInfo{
				.usernameOrId = u"tomatuvorsov"_q,
			});
		},
	});
	builder.addButton({
		.id = u"ayu/chat"_q,
		.title = tr::ayu_LinksChats(),
		.icon = { &st::menuIconChats },
		.label = rpl::single(u"@xgramtalk"_q),
		.onClick = [=] {
			controller->showPeerByLink(Window::PeerByLinkInfo{
				.usernameOrId = u"xgramtalk"_q,
			});
		},
	});
	builder.addButton({
		.id = u"ayu/website"_q,
		.title = tr::ayu_LinksDocumentation(),
		.icon = { &st::menuIconIpAddress },
		.label = rpl::single(u"XGramDocs"_q),
		.onClick = [] {
			QDesktopServices::openUrl(
				u"https://github.com/XGramDesktop/XGramDocs"_q);
		},
	});

	builder.addSkip();
}

const auto kMeta = BuildHelper({
	.id = AyuMain::Id(),
	.parentId = MainId(),
	.title = &tr::ayu_AyuPreferences,
	.icon = &st::menuIconPremium,
}, [](SectionBuilder &builder) {
	BuildLogo(builder);
	builder.addSkip();
	BuildIntro(builder);
	BuildCategories(builder);
	BuildLinks(builder);
});

} // namespace

rpl::producer<QString> AyuMain::title() {
	return tr::ayu_AyuPreferences();
}

AyuMain::AyuMain(
		QWidget *parent,
		not_null<Window::SessionController*> controller)
: Section(parent, controller) {
	setupContent();
}

base::weak_qptr<Ui::RpWidget> AyuMain::createPinnedToTop(
		not_null<QWidget*> parent) {
	const auto row = Ui::CreateChild<Ui::VerticalLayout>(parent);
	const auto field = AddRoundedSearchField(row, tr::ayu_SearchFeatures());
	_search = field.get();
	field->setAccessibleName(tr::ayu_SearchFeatures(tr::now));
	field->setText(_query.current());
	field->customUpDown(true);
	field->changes() | rpl::on_next([=] {
		_query = field->getLastText();
	}, lifetime());

	const auto navigation = lifetime().make_state<KeyNavigation>(_results);
	base::install_event_filter(field, [=](not_null<QEvent*> event) {
		if (event->type() != QEvent::KeyPress) {
			return base::EventFilterResult::Continue;
		}
		const auto press = static_cast<QKeyEvent*>(event.get());
		const auto key = press->key();
		if (key == Qt::Key_Escape && !_query.current().isEmpty()) {
			field->clear();
			return base::EventFilterResult::Cancel;
		}
		if ((key == Qt::Key_Up || key == Qt::Key_Down
			|| key == Qt::Key_PageUp || key == Qt::Key_PageDown)
			&& navigation->handle(press)) {
			return base::EventFilterResult::Cancel;
		}
		return base::EventFilterResult::Continue;
	}, lifetime());
	field->submits() | rpl::on_next([=](Qt::KeyboardModifiers modifiers) {
		auto enter = QKeyEvent(QEvent::KeyPress, Qt::Key_Return, modifiers);
		if (!navigation->handle(&enter) && _firstResult) {
			_firstResult->clicked(Qt::NoModifier, Qt::LeftButton);
		}
	}, lifetime());
	row->show();
	return base::make_weak(row);
}

void AyuMain::setInnerFocus() {
	if (_search) {
		_search->setFocus();
	}
}

void AyuMain::sectionSaveState(std::any &state) {
	state = _query.current();
}

void AyuMain::sectionRestoreState(const std::any &state) {
	if (const auto query = std::any_cast<QString>(&state)) {
		_query = *query;
		if (_search) {
			_search->setText(*query);
		}
	}
}

void AyuMain::setupContent() {
	const auto content = Ui::CreateChild<Ui::VerticalLayout>(this);
	const auto home = content->add(object_ptr<Ui::SlideWrap<Ui::VerticalLayout>>(
		content,
		object_ptr<Ui::VerticalLayout>(content)));
	build(home->entity(), kMeta.build);
	_results = content->add(object_ptr<Ui::VerticalLayout>(content));
	const auto index = lifetime().make_state<std::vector<Feature>>();
	_query.changes() | rpl::on_next([=](const QString &query) {
		const auto words = SearchWords(query);
		_results->clear();
		home->toggle(words.isEmpty(), anim::type::instant);
		if (words.isEmpty()) {
			return;
		}
		if (index->empty()) {
			*index = IndexFeatures(&controller()->session());
		}
		const auto &registry = SearchRegistry::Instance();
		auto section = Type();
		for (const auto &feature : *index) {
			if (!MatchesWords(feature.terms, words)) {
				continue;
			}
			if (section != feature.section) {
				section = feature.section;
				Ui::AddSubsectionTitle(
					_results,
					rpl::single(registry.sectionTitle(section)));
			}
			const auto button = AddButtonWithIcon(
				_results,
				rpl::single(feature.title),
				st::settingsButton,
				{ feature.icon });
			if (!feature.location.isEmpty()) {
				CreateRightLabel(
					button,
					rpl::single(feature.location),
					st::settingsButton,
					rpl::single(feature.title));
			}
			button->setClickedCallback([=, id = feature.id] {
				controller()->setHighlightControlId(id);
				showOther(section);
			});
			if (!_firstResult) {
				_firstResult = button.get();
			}
		}
		if (!_firstResult) {
			_results->add(object_ptr<Ui::FlatLabel>(
				_results,
				tr::lng_search_tab_no_results(),
				st::settingsSearchNoResults),
				st::settingsSearchNoResultsPadding);
		}
		_results->resizeToWidth(_results->width());
	}, lifetime());
	Ui::ResizeFitChild(this, content);
}

Type AyuMainId() {
	return AyuMain::Id();
}

} // namespace Settings
