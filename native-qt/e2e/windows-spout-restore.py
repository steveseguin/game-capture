"""Exercise exact Spout selection with two local publishers and isolated settings."""
import argparse
import os
from pathlib import Path
import subprocess
import time
import uuid

from pywinauto import Application
from windows_screenshot import save_window_png


def wait_for(predicate, label):
    for _ in range(80):
        if predicate():
            return
        time.sleep(.15)
    raise AssertionError(label)


def exercise(exe, sender, report):
    assert (exe.parent / "platforms/qwindows.dll").is_file()
    ini = report / 'VDO.Ninja' / 'Game Capture.ini'
    ini.parent.mkdir(parents=True)
    ini.write_text('[ui]\nminimizeToTrayOnClose=false\n[video]\nsourceMode=spout\n'
                   '[audio]\nsource=none\nchannels=6\n', encoding='utf-8')
    b = 'LocalB' + report.name[:8]
    a = b + '_2'
    processes = []

    def start(program, *args):
        child = subprocess.Popen([program, *args], cwd=program.parent,
            creationflags=subprocess.CREATE_NO_WINDOW, stdout=subprocess.DEVNULL,
            env=dict(os.environ, LOCALAPPDATA=str(report), GAME_CAPTURE_SUPPRESS_FIREWALL_WARNING='1'))
        processes.append(child)
        return child

    def publish(name, pattern):
        proc = start(sender, '--name=' + name, '--pattern=' + pattern, '--duration-ms=360000', '--width=320', '--height=180', '--fps=15')
        time.sleep(.7)
        assert proc.poll() is None
        return proc

    def open_app():
        proc = start(exe, '--settings-dir=' + str(report))
        time.sleep(2)
        app = Application(backend='uia').connect(process=proc.pid, timeout=12)
        win = app.window(title='Game Capture - Powered by VDO.Ninja')
        win.wait('visible', timeout=20)
        return proc, win

    def ready(name):
        controls = win.wrapper_object().descendants()
        preview = next(c for c in controls if c.element_info.automation_id.endswith('selectedPreview'))
        button = next(c for c in controls if c.element_info.automation_id.endswith('goLiveButton'))
        assert 'Stop' not in button.window_text()
        return (button.is_enabled() and name in preview.window_text().splitlines()
                if name else not button.is_enabled())

    def quit_app():
        win.type_keys('%f')
        win.child_window(title='Quit', control_type='MenuItem').invoke()
        assert proc.wait(timeout=10) == 0

    try:
        second = publish(b, 'timestamp')
        publish(a, 'color-bars')
        proc, win = open_app()
        item = win.child_window(title_re=b + ' - .*', control_type='ListItem')
        item.wait('visible', timeout=8)
        assert ready(None)
        item.select()
        wait_for(lambda: ready(b), 'manual selection')
        quit_app()
        assert 'spoutSender=' + b in ini.read_text(encoding='utf-8')
        proc, win = open_app()
        wait_for(lambda: ready(b), 'exact sender after restart')
        save_window_png(win, report / 'restored.png')
        quit_app()
        second.terminate()
        second.wait(timeout=5)
        proc, win = open_app()
        win.child_window(title_re=a + '.*', control_type='ListItem').wait('visible', timeout=8)
        assert ready(None)
        publish(b, 'timestamp')
        wait_for(lambda: ready(b), 'delayed exact sender')
        win.child_window(title_re=a + '.*', control_type='ListItem').select()
        wait_for(lambda: ready(a), 'manual override')
        quit_app()
        proc, win = open_app()
        wait_for(lambda: ready(a), 'override after restart')
        quit_app()
        assert 'channels=6' in ini.read_text(encoding='utf-8')
        print('Exact restore, missing sender, late discovery and manual override passed')
    finally:
        for child in reversed(processes):
            if child.poll() is None:
                child.terminate()
                child.wait(timeout=5)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--publisher', required=True, type=Path)
    parser.add_argument('--sender', required=True, type=Path)
    parser.add_argument('--reports', required=True, type=Path)
    args = parser.parse_args()
    exercise(args.publisher.resolve(), args.sender.resolve(), args.reports.resolve() / uuid.uuid4().hex)
