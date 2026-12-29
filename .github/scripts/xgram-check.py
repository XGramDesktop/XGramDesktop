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
    "cross_send.cpp", "round_video.cpp", "journal.cpp",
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
print("Text, crop, duration and transfer tests passed.")
