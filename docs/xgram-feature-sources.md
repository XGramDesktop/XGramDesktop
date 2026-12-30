# XGram 7.5.4 development notes

Text document extension mapping, preview limits and code block layout adapted from
[exDesktop, history_view_document.cpp](https://github.com/metawka/exDesktop/blob/e309d4aeebd9e0e0e46eda62d64bf0ec5eb2b656/Telegram/SourceFiles/history/view/media/history_view_document.cpp)
under [GPLv3](https://github.com/metawka/exDesktop/blob/e309d4aeebd9e0e0e46eda62d64bf0ec5eb2b656/LICENSE).
XGram uses local files only, queued decoding and an independently opened text reader.

Additional references are from the same GPLv3 revision of
[exDesktop](https://github.com/metawka/exDesktop/tree/e309d4aeebd9e0e0e46eda62d64bf0ec5eb2b656/Telegram/SourceFiles/exd).
The full player, music browser, grouped rows, loading placeholders and menu
checkmarks are adapted from [exDesktop 7.5.4.1](https://github.com/metawka/exDesktop/tree/28efb4c51f2f4714019fcc1b35d17548bdaba5a7/Telegram/SourceFiles/exd)
under [GPLv3](https://github.com/metawka/exDesktop/blob/28efb4c51f2f4714019fcc1b35d17548bdaba5a7/LICENSE).
The files used are `exd_full_player`, `exd_player_library`, `exd_player_queue`,
`exd_grouped_row.h`, `exd_loading_skeleton.h` and `exd_menu_check.h`.
The [PDF header and page badge](https://github.com/metawka/exDesktop/blob/28efb4c51f2f4714019fcc1b35d17548bdaba5a7/Telegram/SourceFiles/exd/exd_pdf_viewer.cpp),
[box styles](https://github.com/metawka/exDesktop/blob/28efb4c51f2f4714019fcc1b35d17548bdaba5a7/Telegram/SourceFiles/settings/settings.style)
and [preview click handling](https://github.com/metawka/exDesktop/blob/28efb4c51f2f4714019fcc1b35d17548bdaba5a7/Telegram/SourceFiles/history/view/media/history_view_document.cpp)
are adapted from the same revision. Changes for XGram on 2026-12-30
include a session-bound queue of message IDs in the Telegram player, native
settings and translated labels, opt-in lyrics lookup and a zoomable PDF
canvas with serial rendering from a bounded in-memory source.

The message menu, counter and templates were informed by
`exd_menu.cpp`, `exd_chars_counter.h` and the chat controls.
XGram uses the native Telegram layouts, account settings, menus and editor timeline.

Video decoding and transcoding, crop preview and attachment menu adapted from
[exDesktop round video](https://github.com/metawka/exDesktop/blob/e309d4aeebd9e0e0e46eda62d64bf0ec5eb2b656/Telegram/SourceFiles/exd/exd_round_video.cpp)
and [SendFilesBox](https://github.com/metawka/exDesktop/blob/e309d4aeebd9e0e0e46eda62d64bf0ec5eb2b656/Telegram/SourceFiles/boxes/send_files_box.cpp)
under the same license. XGram adds manual trim, silent preview, checked delivery and cancellation.

Cross-account selection and media preparation were informed by
[exDesktop cross send](https://github.com/metawka/exDesktop/blob/e309d4aeebd9e0e0e46eda62d64bf0ec5eb2b656/Telegram/SourceFiles/exd/exd_cross_send.cpp)
under GPLv3. XGram uses a separate recipient controller and direct channel
resolution or an explicit local copy. No intermediate chat is used.

Read boundaries and per-user presence transitions take behavioural inspiration from
[ReadTimeHelper](https://github.com/entinyGram/android/blob/fa3164b0009211896139ab2b13efcea6fe553f6d/src/fork/helpers/chat/ReadTimeHelper.kt)
and [PresenceHelper](https://github.com/entinyGram/android/blob/fa3164b0009211896139ab2b13efcea6fe553f6d/src/fork/helpers/security/PresenceHelper.kt).
The implementation is independent C++ with a separate SQLite data file. No Android assets or libraries are included.

Copyright (c) 2026 Oleksii Kulinich

Permission is hereby granted, free of charge, to any person obtaining
a copy of the source code and associated documentation (the
“Software”), to use, copy, modify, merge, publish, distribute,
sublicense, and sell the Software for any purpose.

The above copyright notices and this permission notice shall be
included in all copies or substantial portions of the Software.

The entinyGram name, logos, app icons, and other distinctive branding
and visual identity are excluded from this license. You must obtain
prior written permission from the relevant rights holder to use,
reproduce, adapt, or distribute these elements, including in forks
and modified versions. You may refer to entinyGram to identify the
original project, provided you do not imply official affiliation,
endorsement, or origin.

THE SOFTWARE IS PROVIDED “AS IS”, WITHOUT WARRANTY OF ANY KIND,
EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES
OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND
NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS
BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN
ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN
CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
THE SOFTWARE.
