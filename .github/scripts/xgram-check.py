from pathlib import Path
import subprocess

out = Path("out")
sources = {
    "api_updates.cpp", "api_who_reacted.cpp", "apiwrap.cpp",
    "ayu_settings.cpp", "settings_ayu.cpp", "settings_chats.cpp",
    "send_files_box.cpp", "history_widget.cpp", "history_view_chat_section.cpp",
    "history_view_context_menu.cpp", "history_view_scheduled_section.cpp",
    "history_view_document.cpp", "info_profile_actions.cpp", "main_account.cpp",
    "main_session.cpp", "window_peer_menu.cpp", "log_store.cpp", "recorder.cpp",
    "cross_send.cpp", "round_video.cpp", "journal.cpp", "compose_tools.cpp",
    "message_menu.cpp", "music_player.cpp", "pdf_viewer.cpp", "message_field.cpp",
    "history_inner_widget.cpp", "history_view_compose_controls.cpp",
    "history_view_message.cpp", "history_view_sticker.cpp", "history_view_gif.cpp",
    "main_session_settings.cpp", "media_player_instance.cpp", "media_player_widget.cpp",
    "data_session.cpp", "full_player.cpp", "player_library.cpp", "context_menu.cpp",
}
targets = subprocess.check_output(
    ["ninja", "-C", str(out), "-t", "targets", "all"], text=True
).splitlines()
objects = []
for line in targets:
    path = line.split(": ", 1)[0].replace("\\", "/")
    if "/Telegram.dir/" in path and path.endswith(".obj") and Path(path).stem in sources:
        objects.append(path)
print(f"Checking {len(objects)} client objects", flush=True)
subprocess.run(
    ["ninja", "-C", str(out), "-j4", "-k0", "test_xgram_features", *objects],
    check=True,
)
binary = next(out.rglob("test_xgram_features.exe"))
subprocess.run([str(binary.resolve())], check=True)
print("Chat tools, queue, text, crop, duration and transfer tests passed.")
