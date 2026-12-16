"""Exercise an explicitly named input in the packaged GUI. Local preview only."""
import argparse
import json
import os
from pathlib import Path
import subprocess
import time
import uuid

from pywinauto import Application


def named(window, suffix):
    return next(c for c in window.descendants() if
                (c.element_info.automation_id or '').endswith('.' + suffix))


def run(exe, root, device):
    ini = root / 'VDO.Ninja' / 'Game Capture.ini'
    ini.parent.mkdir(parents=True)
    ini.write_text('[ui]\nadvancedVisible=true\nminimizeToTrayOnClose=false\n'
                   '[audio]\nsource=none\nchannels=6\nincludeMicrophone=true\n'
                   'microphoneDeviceId=' + device['id'] + '\n', encoding='utf-8')
    route = [2, 1, 0, 0, 1, 2]
    for attempt in range(2):
        process = subprocess.Popen([exe, '--settings-dir=' + str(root)], cwd=exe.parent,
            env=dict(os.environ, LOCALAPPDATA=str(root), GAME_CAPTURE_SUPPRESS_FIREWALL_WARNING='1'))
        try:
            app = Application(backend='uia').connect(process=process.pid, timeout=12)
            window = app.window(title='Game Capture - Powered by VDO.Ninja')
            window.wait('visible', timeout=18)
            time.sleep(1)
            assert device['name'] in named(window, 'microphoneDeviceSelect').selected_text()
            toggle = named(window, 'audioEncodingToggle')
            if not toggle.get_toggle_state():
                toggle.toggle()
            named(window, 'inputRoutingButton').invoke()
            panel = app.window(title='Six-channel input routing', top_level_only=False)
            panel.wait('visible', timeout=8)
            controls = [named(panel, 'inputSlot%d' % i).iface_range_value for i in range(1, 7)]
            if not attempt:
                assert [x.CurrentValue for x in controls] == list(range(1, 7))
                for slot, value in zip(controls, route):
                    slot.SetValue(value)
                preview = named(panel, 'previewInputs')
                preview.invoke()
                time.sleep(2)
                labels = [c.window_text() for c in panel.descendants(control_type='Text')]
                status = next((s for s in labels if ' inputs at ' in s), None)
                assert status and preview.window_text() == 'Stop preview', labels
                print(status)
                preview.invoke()
            assert [x.CurrentValue for x in controls] == route
            panel.child_window(title='OK', control_type='Button').invoke()
            time.sleep(.4)
            window.close()
            assert process.wait(timeout=10) == 0
        finally:
            if process.poll() is None:
                process.kill()
                process.wait()
    print('Saved routing restored after restart', route)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--publisher', required=True, type=Path)
    parser.add_argument('--reports', required=True, type=Path)
    parser.add_argument('--device', required=True, help='Exact name from --list-sources=audio-inputs')
    args = parser.parse_args()
    exe = args.publisher.resolve()
    assert (exe.parent / 'platforms/qwindows.dll').is_file()
    listing = json.loads(subprocess.check_output([exe, '--list-sources=audio-inputs'], timeout=10))
    matches = [d for d in listing['sources'] if d['name'] == args.device]
    assert len(matches) == 1, 'Expected one matching device'
    run(exe, args.reports.resolve() / uuid.uuid4().hex, matches[0])
