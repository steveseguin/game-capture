"""Exercise an explicitly named input in the packaged GUI. Local preview only."""
import argparse
import json
import os
from pathlib import Path
import subprocess
import time
import uuid

from pywinauto import Application
from pywinauto.keyboard import send_keys


def named(window, suffix):
    return next(c for c in window.descendants() if
                (c.element_info.automation_id or '').endswith('.' + suffix))


def run(exe, root, device, expect_signal, expect_silence):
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
            controls = [named(panel, 'inputSlot%d' % i) for i in range(1, 7)]
            def choose(slot, value):
                slot.click_input()
                send_keys('{HOME}' + '{DOWN}' * value + '{ENTER}', pause=.08)
            def current():
                return [int(x.selected_text().split(' ')[0]) if x.selected_text() != 'None' else 0 for x in controls]
            if not attempt:
                assert current() == list(range(1, 7))
                preview = named(panel, 'previewInputs')
                labels = [c.window_text() for c in panel.descendants(control_type='Text')]
                status = next((s for s in labels if ' inputs at ' in s), None)
                assert status and preview.window_text() == 'Stop preview', labels
                print(status)
                for slot, value in zip(controls, route):
                    choose(slot, value)
                if device['id'].startswith('asio:'):
                    titles = [c.selected_text() for c in controls]
                    assert titles[0] == titles[5] and titles[1] == titles[4] and titles[2:4] == ['None', 'None'], titles
                    assert all(' - ' in t and 'Unavailable' not in t for t in titles[:2])
                    print('Driver channels', ascii(titles))
                if expect_silence:
                    time.sleep(3.2)
                    message = named(panel, 'inputPreviewStatus').window_text()
                    assert 'No signal' in message, message
                    print('Silent input warning', ascii(message))
                if expect_signal:
                    meters = panel.descendants(control_type='ProgressBar')
                    assert len(meters) == 6
                    def levels():
                        return [m.iface_range_value.CurrentValue for m in meters]
                    readings = levels()
                    assert [v > 0 for v in readings] == [bool(i) for i in route], readings
                    choose(controls[0], 0)
                    time.sleep(.4)
                    assert levels()[0] == 0
                    choose(controls[0], route[0])
                    time.sleep(.4)
                    assert levels()[0] > 0
                    print('Live meters followed routing', readings)
                preview.invoke()
                if expect_signal:
                    time.sleep(.3)
                    assert levels() == [0] * 6
            assert current() == route, current()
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
    parser.add_argument('--expect-signal', action='store_true',
                        help='Require active inputs 1 and 2 and verify all six preview meters')
    parser.add_argument('--expect-silence', action='store_true',
                        help='Check the quiet-input warning with a silent ASIO device')
    args = parser.parse_args()
    exe = args.publisher.resolve()
    assert (exe.parent / 'platforms/qwindows.dll').is_file()
    listing = json.loads(subprocess.check_output([exe, '--list-sources=audio-inputs'], timeout=10))
    matches = [d for d in listing['sources'] if d['name'] == args.device]
    assert len(matches) == 1, 'Expected one matching device'
    run(exe, args.reports.resolve() / uuid.uuid4().hex, matches[0], args.expect_signal, args.expect_silence)
