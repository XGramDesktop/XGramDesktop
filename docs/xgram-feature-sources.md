# XGram 7.5.4 development notes

Text document extension mapping, preview limits and code block layout adapted from
[exDesktop, history_view_document.cpp](https://github.com/metawka/exDesktop/blob/e309d4aeebd9e0e0e46eda62d64bf0ec5eb2b656/Telegram/SourceFiles/history/view/media/history_view_document.cpp)
under [GPLv3](https://github.com/metawka/exDesktop/blob/e309d4aeebd9e0e0e46eda62d64bf0ec5eb2b656/LICENSE).
XGram uses local files only, queued decoding and an independently opened text reader.

Video decoding and transcoding, crop preview and attachment menu adapted from
[exDesktop round video](https://github.com/metawka/exDesktop/blob/e309d4aeebd9e0e0e46eda62d64bf0ec5eb2b656/Telegram/SourceFiles/exd/exd_round_video.cpp)
and [SendFilesBox](https://github.com/metawka/exDesktop/blob/e309d4aeebd9e0e0e46eda62d64bf0ec5eb2b656/Telegram/SourceFiles/boxes/send_files_box.cpp)
under the same license. XGram adds manual trim, silent preview, checked delivery and cancellation.

Cross-account selection and media preparation were informed by
[exDesktop cross send](https://github.com/metawka/exDesktop/blob/e309d4aeebd9e0e0e46eda62d64bf0ec5eb2b656/Telegram/SourceFiles/exd/exd_cross_send.cpp)
under GPLv3. XGram uses a separate recipient controller and direct channel
resolution or an explicit local copy. No intermediate chat is used.
