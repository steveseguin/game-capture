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


def run(exe, root, device, expect_signal, expect_silence, channels):
    ini = root / 'VDO.Ninja' / 'Game Capture.ini'
    ini.parent.mkdir(parents=True)
    ini.write_text('[ui]\nadvancedVisible=true\nminimizeToTrayOnClose=false\n'
                   f'[audio]\nsource=none\nchannels={channels}\nincludeMicrophone=true\n'
                   'microphoneDeviceId=' + device['id'] + '\n', encoding='utf-8')
    route = [2, 1, 0, 0, 1, 2][:channels]
    title = {1: 'Mono', 2: 'Stereo', 6: 'Six-channel'}[channels] + ' input routing'
    for attempt in range(3):
        process = subprocess.Popen([exe, '--settings-dir=' + str(root)], cwd=exe.parent,
            env=dict(os.environ, LOCALAPPDATA=str(root), GAME_CAPTURE_SUPPRESS_FIREWALL_WARNING='1'))
        try:
            app = Application(backend='uia').connect(process=process.pid, timeout=12)
            window = app.window(title='Game Capture - Powered by VDO.Ninja')
            window.wait('visible', timeout=18)
            window.maximize()
            time.sleep(1)
            source = named(window, 'audioSourceSelect')
            mic = named(window, 'microphoneDeviceSelect')
            def reveal(combo):
                window.set_focus()
                viewport = window.rectangle()
                pos = (viewport.width() - 8, 150)
                for _ in range(40):
                    y = combo.rectangle().mid_point().y
                    if viewport.top + 55 < y < viewport.bottom - 40:
                        break
                    window.wheel_mouse_input(coords=pos, wheel_dist=4 if y < viewport.top + 55 else -4)
                    time.sleep(.15)
                else:
                    raise AssertionError((combo.rectangle(), viewport))
                time.sleep(.15)
            def select(combo, keys):
                reveal(combo)
                combo.click_input()
                send_keys(keys + '{ENTER}', pause=.05)
                time.sleep(.2)

            mode = named(window, 'sourceModeSelect')
            if attempt == 2:
                # Restoring a previous Window preference must not undo No audio.
                assert mode.selected_text() == 'Camera / Webcam', mode.selected_text()
                assert source.selected_text() == 'No audio', source.selected_text()
                assert mic.selected_text() == 'No microphone', mic.selected_text()
                select(mode, '{HOME}')
                assert mode.selected_text() == 'Window', mode.selected_text()
                assert source.selected_text() == 'No audio', source.selected_text()
                assert mic.selected_text() == 'No microphone', mic.selected_text()
                window.close()
                assert process.wait(timeout=10) == 0
                continue

            assert device['name'] in mic.selected_text()
            assert source.selected_text() == 'Selected microphone/input', source.selected_text()
            if not attempt:
                # None and the default input precede the enumerated devices.
                selected = '{HOME}' + '{DOWN}' * (2 + device['index'])
                select(mic, '{HOME}')
                assert source.selected_text() == 'No audio'
                select(mic, '{HOME}{DOWN}')
                assert 'default microphone/input' in mic.selected_text(), mic.selected_text()
                assert source.selected_text() == 'Selected microphone/input'
                select(mic, selected)
                assert device['name'] in mic.selected_text()
                assert source.selected_text() == 'Selected microphone/input'
            toggle = named(window, 'audioEncodingToggle')
            if not toggle.get_toggle_state():
                toggle.toggle()
            button = named(window, 'inputRoutingButton')
            reveal(button)
            button.click_input()
            panel = app.window(title=title, top_level_only=False)
            panel.wait('visible', timeout=8)
            controls = [named(panel, 'inputSlot%d' % i) for i in range(1, channels + 1)]
            def choose(slot, value):
                slot.click_input()
                send_keys('{HOME}' + '{DOWN}' * value + '{ENTER}', pause=.08)
            def current():
                return [int(x.selected_text().split(' ')[0]) if x.selected_text() != 'None' else 0 for x in controls]
            if not attempt:
                preview = named(panel, 'previewInputs')
                labels = [c.window_text() for c in panel.descendants(control_type='Text')]
                status = next((s for s in labels if ' inputs at ' in s or ' input at ' in s), None)
                assert status and preview.window_text() == 'Stop preview', labels
                print(status)
                if channels == 2 and status.startswith('1 input at '):
                    route = [1, 1]
                    assert current() == route, current()
                    choose(controls[1], 0)
                    panel.child_window(title='Reset', control_type='Button').click_input()
                    assert current() == route, current()
                else:
                    assert current() == list(range(1, channels + 1)), current()
                    for slot, value in zip(controls, route):
                        choose(slot, value)
                if device['id'].startswith('asio:'):
                    titles = [c.selected_text() for c in controls]
                    if channels == 6:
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
                    assert len(meters) == channels
                    def levels():
                        return [m.iface_range_value.CurrentValue for m in meters]
                    readings = levels()
                    assert [v > 0 for v in readings] == [bool(i) for i in route], readings
                    choose(controls[0], 0)
                    time.sleep(.4)
                    assert levels()[0] == 0
                    if route == [1, 1]:
                        panel.child_window(title='Reset', control_type='Button').click_input()
                    else:
                        choose(controls[0], route[0])
                    time.sleep(.4)
                    assert levels()[0] > 0
                    print('Live meters followed routing', readings)
                preview.click_input()
                if expect_signal:
                    time.sleep(.3)
                    assert levels() == [0] * channels
            assert current() == route, current()
            panel.child_window(title='OK', control_type='Button').click_input()
            time.sleep(.4)
            if attempt:
                select(mode, '{HOME}{DOWN}')
                assert mode.selected_text() == 'Camera / Webcam', mode.selected_text()
                assert device['name'] in mic.selected_text()
                select(source, '{END}')
                assert source.selected_text() == 'No audio', source.selected_text()
                assert mic.selected_text() == 'No microphone', mic.selected_text()
            window.close()
            assert process.wait(timeout=10) == 0
        finally:
            if process.poll() is None:
                process.kill()
                process.wait()
    settings = ini.read_text('utf-8').splitlines()
    assert 'source=none' in settings and 'includeMicrophone=false' in settings and 'microphoneDeviceId=none' in settings
    print('Saved routing restored after restart', route)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--publisher', required=True, type=Path)
    parser.add_argument('--reports', required=True, type=Path)
    parser.add_argument('--channels', type=int, choices=(1, 2, 6), default=6)
    parser.add_argument('--device', required=True, help='Exact name from --list-sources=audio-inputs')
    parser.add_argument('--expect-signal', action='store_true',
                        help='Require active inputs 1 and 2 and verify all preview meters')
    parser.add_argument('--expect-silence', action='store_true',
                        help='Check the quiet-input warning with a silent ASIO device')
    args = parser.parse_args()
    exe = args.publisher.resolve()
    assert (exe.parent / 'platforms/qwindows.dll').is_file()
    listing = json.loads(subprocess.check_output([exe, '--list-sources=audio-inputs'], timeout=10))
    matches = [d for d in listing['sources'] if d['name'] == args.device]
    assert len(matches) == 1, 'Expected one matching device'
    matches[0]['index'] = listing['sources'].index(matches[0])
    run(exe, args.reports.resolve() / uuid.uuid4().hex, matches[0], args.expect_signal, args.expect_silence, args.channels)
