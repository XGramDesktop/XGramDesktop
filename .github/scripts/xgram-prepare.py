"""Run independent portions of the pinned Windows dependency recipe in CI."""
import os
from pathlib import Path
import subprocess
import sys

part = sys.argv[1]
root = Path(__file__).resolve().parents[2]
recipe = root / 'Telegram/build/prepare/prepare.py'
qt = 'qt_' + os.environ['QT']
groups = {
    'rust': 'patches rust tlottie wallet-engine tinyasr tinylid tmath tmarkdown tdesktop_rust',
    'qt': 'patches msys64 python jom zlib mozjpeg libwebp liblcms2 qt6_windows7 tg_angle ' + qt,
}
text = recipe.read_text(encoding='utf-8')
if part == 'qt':
    text = text.replace('SET CONFIGURATIONS=-debug-and-release', 'SET CONFIGURATIONS=-release')
    text = text.replace('        -force-debug-info ^\n', '')
    commands = '    cmake --build . --config Debug\n    cmake --install . --config Debug\n    cmake --build .\n    cmake --install .'
    if text.count(commands) != 1:
        raise RuntimeError('Check the new Qt build steps')
    text = text.replace(commands, '    cmake --build . --config Release\n    cmake --install . --config Release')
    text = text.replace('git submodule update --init --recursive --progress qtbase', 'git submodule update --init --recursive --depth=1 qtbase')
if part == 'media':
    excluded = set(groups['rust'].split()) - {'patches'}
    excluded.update(('qt6_windows7', 'tg_angle', qt))
    text = text.replace('    runStages()\n', '    stages[:] = [s for s in stages if s["name"] not in ' + repr(sorted(excluded)) + ']\n    runStages()\n')
    stages = []
else:
    stages = groups[part].split()
recipe.write_text(text, encoding='utf-8')
subprocess.run([sys.executable, str(recipe), 'silent', *stages], cwd=root.parent, check=True)
