#pragma once

#include <crl/crl_time.h>
#include <QtCore/QByteArray>
#include <QtCore/QString>
#include "base/basic_types.h"

namespace Ui {
class GenericBox;
}

namespace XGram::RoundVideo {

struct Result {
	QByteArray content;
	crl::time duration = 0;
	bool silent = false;
};

void Editor(
	not_null<Ui::GenericBox*> box,
	QString path,
	Fn<void(Result)> ready);

}
