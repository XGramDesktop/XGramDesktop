<p align="center">
  <a href="https://github.com/XGramDesktop/XGramDesktop/releases/latest"><img width="100%" src=".github/assets/cover-ru.png" alt="XGram Desktop · Windows x64"></a>
</p>

<p align="center">
  <strong><a href="https://github.com/XGramDesktop/XGramDesktop/releases/latest">Скачать для Windows</a></strong> &nbsp; · &nbsp; <a href="https://xgramdesktop.github.io/XGramDocs/ru/">Справка</a> &nbsp; · &nbsp; <a href="https://t.me/xgramtalk">XGram Talk</a> &nbsp; · &nbsp; <a href="README.md">English</a>
</p>

XGram Desktop — независимый клиент Telegram для Windows. В ZIP уже есть приложение и все необходимые модули.

**[Скачать 7.5.4 для Windows x64](https://github.com/XGramDesktop/XGramDesktop/releases/download/v7.5.4/XGram-7.5.4-Windows-x64-portable.zip)** · [Что нового](https://github.com/XGramDesktop/XGramDesktop/releases/tag/v7.5.4) · [Все версии](https://github.com/XGramDesktop/XGramDesktop/releases)

## Возможности XGram

- **[Все аккаунты](https://xgramdesktop.github.io/XGramDocs/ru/desktop.html#accounts)** собирают чаты из разных профилей в одном списке. Зажми **Alt** и нажми на чат, чтобы открыть предпросмотр без сброса выделения.
- **[Detox](https://xgramdesktop.github.io/XGramDocs/ru/features.html#detox)** скрывает аватарки, размывает превью и приостанавливает уведомления. Наведи курсор на чат, чтобы увидеть сообщение.
- **[Подарки](https://xgramdesktop.github.io/XGramDocs/ru/features.html#gifts)** можно фильтровать по коллекции, модели, фону и символу. Проведи мышью по нескольким подаркам, чтобы выделить их.
- **[Настройки XGram](https://xgramdesktop.github.io/XGramDocs/ru/features.html#search)** помогают найти параметры приватности, оформления и виджета курсов по названию.

## Установка и помощь

Распакуй архив перед запуском `XGram.exe`. Оставь рядом `modules` и `TelegramForcePortable`. Перед обновлением закрой XGram и сохрани резервную копию. Никому не передавай `tdata`, коды входа и пароли.

[Инструкция](https://xgramdesktop.github.io/XGramDocs/ru/installation.html) · [Приватность](https://xgramdesktop.github.io/XGramDocs/ru/privacy.html) · [Сообщить об ошибке](https://github.com/XGramDesktop/XGramDesktop/issues/new/choose)

## Разработка

Для сборки версии 7.5.4 скачай исходный код по тегу вместе с подмодулями.

```sh
git clone --recursive --branch v7.5.4 https://github.com/XGramDesktop/XGramDesktop.git
```

[Windows](docs/building-win-x64.md) · [Linux](docs/building-linux.md) · [macOS](docs/building-mac.md) · [Как помочь](.github/CONTRIBUTING.md)

Лицензия — [GPLv3 с исключением для OpenSSL](LICENSE).
