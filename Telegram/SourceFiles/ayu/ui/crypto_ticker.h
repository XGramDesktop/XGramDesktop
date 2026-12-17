#pragma once

#include "ui/widgets/buttons.h"

namespace Ui {
class PopupMenu;
} // namespace Ui

namespace XGram {

[[nodiscard]] QStringList CryptoSymbols();
[[nodiscard]] QString CryptoName(const QString &symbol);
[[nodiscard]] bool CryptoTickerEnabled();
[[nodiscard]] rpl::producer<bool> CryptoTickerEnabledValue();
[[nodiscard]] QString CryptoTickerSymbol();
[[nodiscard]] rpl::producer<QString> CryptoTickerSymbolValue();
void SetCryptoTickerEnabled(bool enabled);
void SetCryptoTickerSymbol(QString symbol);

class CryptoTicker final : public Ui::RippleButton {
public:
	explicit CryptoTicker(QWidget *parent);
	~CryptoTicker();

	[[nodiscard]] int preferredWidth(int height) const;
	[[nodiscard]] int fittedWidth(int height, int maximum) const;
	[[nodiscard]] rpl::producer<> preferredWidthChanges() const;

protected:
	void paintEvent(QPaintEvent *event) override;
	void contextMenuEvent(QContextMenuEvent *event) override;

private:
	void showMenu(QPoint position);
	base::unique_qptr<Ui::PopupMenu> _menu;
	QString _quote;
	QString _price;
	rpl::event_stream<> _preferredWidthChanges;
};

} // namespace XGram
