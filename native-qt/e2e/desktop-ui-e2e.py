"""Exercise the packaged Windows GUI and observe OS side effects without muting them."""
from windows_screenshot import save_window_png
import argparse
import ctypes
from ctypes import wintypes
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import threading
import time
import uuid
import urllib.parse
import urllib.request
import winreg


SOURCE_TITLE = "Game Capture Desktop Workflow Source"
SETTINGS_KEY = r"Software\VDO.Ninja\Game Capture"


def source_window():
    import tkinter
    root = tkinter.Tk()
    root.title(SOURCE_TITLE)
    root.geometry("640x360+10+10")
    label = tkinter.Label(root, font=("Arial", 22))
    label.pack()
    def tick():
        label.config(text="Desktop workflow source\n" + str(time.monotonic()))
        root.after(100, tick)
    tick()
    tone = next((arg.split('=', 1)[1] for arg in sys.argv if arg.startswith('--tone-file=')), None)
    if tone:
        import winsound
        winsound.PlaySound(tone, winsound.SND_FILENAME | winsound.SND_ASYNC | winsound.SND_LOOP)
    try:
        root.mainloop()
    finally:
        if tone:
            winsound.PlaySound(None, 0)


def snapshot(path):
    try:
        with winreg.OpenKey(winreg.HKEY_CURRENT_USER, path) as key:
            children, values, _ = winreg.QueryInfoKey(key)
            return {
                "values": [winreg.EnumValue(key, i) for i in range(values)],
                "children": {winreg.EnumKey(key, i): snapshot(path + "\\" + winreg.EnumKey(key, i))
                             for i in range(children)},
            }
    except FileNotFoundError:
        return {}


def restore(path, saved):
    current = snapshot(path)
    if not current and not saved:
        return
    with winreg.CreateKey(winreg.HKEY_CURRENT_USER, path) as key:
        expected = {v[0] for v in saved.get("values", [])}
        for name, _, _ in current.get("values", []):
            if name not in expected:
                winreg.DeleteValue(key, name)
        for name, value, kind in saved.get("values", []):
            winreg.SetValueEx(key, name, 0, kind, value)
    for name in set(current.get("children", {})) | set(saved.get("children", {})):
        restore(path + "\\" + name, saved.get("children", {}).get(name, {}))
    if not saved:
        winreg.DeleteKey(winreg.HKEY_CURRENT_USER, path)


def setting(group, name, value):
    with winreg.CreateKey(winreg.HKEY_CURRENT_USER, SETTINGS_KEY + "\\" + group) as key:
        winreg.SetValueEx(key, name, 0, winreg.REG_SZ, value)


def wait_for(predicate, description, timeout=12):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if predicate():
            return
        time.sleep(.1)
    raise AssertionError("Timed out: " + description)


def application_window(pid, timeout=20):
    import pywintypes
    import win32con
    import win32gui
    import win32process
    from pywinauto import Desktop

    # UIA can return duplicate title/process entries across rapid app restarts.
    # Resolve the real visible top-level HWND first, then bind UIA to that HWND.
    handles = []

    def find():
        handles.clear()

        def visit(hwnd, _):
            try:
                if (win32gui.IsWindowVisible(hwnd) and
                        win32process.GetWindowThreadProcessId(hwnd)[1] == pid and
                        win32gui.GetWindow(hwnd, win32con.GW_OWNER) == 0 and
                        win32gui.GetWindowText(hwnd) == "Game Capture - Powered by VDO.Ninja"):
                    handles.append(hwnd)
            except pywintypes.error:
                pass  # Another window can disappear during enumeration.

        win32gui.EnumWindows(visit, None)
        if len(handles) > 1:
            raise AssertionError("Multiple visible application windows: " + str(handles))
        return len(handles) == 1

    wait_for(find, "visible application HWND", timeout)
    return Desktop(backend="uia").window(handle=handles[0])


OBSERVER = r"""
const hooked = new Set();
Process.attachModuleObserver({ onAdded(module) {
    for (const name of ['PlaySoundW', 'PlaySoundA', 'MessageBeep', 'Beep']) {
        const addr = module.findExportByName(name);
        if (!addr || hooked.has(addr.toString())) continue;
        hooked.add(addr.toString());
        Interceptor.attach(addr, { onEnter(args) {
            let sound = null;
            if (name.startsWith('PlaySound') && args[0].compare(ptr(65535)) > 0) {
                try { sound = name.endsWith('W') ? args[0].readUtf16String() : args[0].readUtf8String(); } catch (_) {}
            }
            send({kind:'sound', api:name, sound:sound});
        }});
        send({kind:'hook', api:name});
    }
    if (module.name.toLowerCase() === 'shell32.dll') {
        Interceptor.attach(module.getExportByName('Shell_NotifyIconW'), { onEnter(args) {
            const data = args[1];
            if (data.readU32() < 952) return;
            if (args[0].toUInt32() === 0) {
                send({kind:'tray_handle', hwnd:data.add(8).readPointer().toString(),
                      callback:data.add(24).readU32(), id:data.add(16).readU32()});
            }
            if (data.add(20).readU32() & 0x10) {
                send({kind:'tray', message:data.add(304).readUtf16String(), flags:data.add(948).readU32()});
            }
        }});
    }
    if (module.name.toLowerCase() === 'qt6gui.dll') {
        const exp = module.enumerateExports().find(e => e.name.includes('updateAccessibility@QAccessible'));
        if (!exp) throw Error('Qt accessibility observer could not attach');
        Interceptor.attach(exp.address, { onEnter(args) {
            const type = args[0].add(Process.pointerSize).readU32();
            if (type === 2 || type === 0x80d0) send({kind:'accessibility', event:type});
        }});
        send({kind:'hook', api:'QAccessible::updateAccessibility'});
    }
}});
"""


def main():
    import frida
    import win32api
    import win32con
    import win32event
    import win32process
    from pywinauto import Application

    parser = argparse.ArgumentParser()
    parser.add_argument("--publisher", required=True)
    parser.add_argument("--probe-helper", required=True)
    parser.add_argument("--report-dir", required=True)
    parser.add_argument("--deny-borderless-interface", action="store_true",
                        help="Return Windows 10's E_NOINTERFACE for the real capture session's optional border API")
    parser.add_argument("--observe-capture-compatibility", action="store_true")
    parser.add_argument("--record-system-audio", action="store_true",
                        help="Save actual Windows loopback during quiet UI workflows (requires soundcard/NumPy)")
    args = parser.parse_args()
    exe = Path(args.publisher).resolve(strict=True)
    helper = Path(args.probe_helper).resolve(strict=True)
    if not (exe.parent / "platforms/qwindows.dll").is_file():
        raise RuntimeError("A complete Windows package is required")
    run_dir = Path(args.report_dir).resolve() / str(uuid.uuid4())
    run_dir.mkdir(parents=True)
    device = frida.get_local_device()
    if any(p.name.lower() == "game-capture.exe" for p in device.enumerate_processes()):
        raise RuntimeError("Close existing Game Capture sessions before the desktop workflow")
    saved = snapshot(SETTINGS_KEY)
    events, checks = [], []
    phase = "startup"
    pid = None
    source = None
    failure = None
    user32 = ctypes.WinDLL("user32", use_last_error=True)
    user32.SendMessageTimeoutW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM,
                                        wintypes.LPARAM, wintypes.UINT, wintypes.UINT,
                                        ctypes.POINTER(ctypes.c_size_t)]
    user32.SendMessageTimeoutW.restype = wintypes.LPARAM
    user32.PostMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM]
    user32.IsWindowVisible.argtypes = [wintypes.HWND]
    stop_monitor = threading.Event()
    stop_audio = threading.Event()
    monitor_thread = None
    samples = []
    system_audio = {"blocks": []}
    audio_thread = None

    def record_system_audio():
        try:
            import numpy as np
            import soundcard as sc
            import wave
            speaker = sc.default_speaker()
            device = sc.get_microphone(id=speaker.id, include_loopback=True)
            with wave.open(str(run_dir / "system-output.wav"), "wb") as wav:
                wav.setnchannels(2)
                wav.setsampwidth(2)
                wav.setframerate(48000)
                with device.recorder(samplerate=48000, channels=[0, 1]) as recorder:
                    system_audio["device"] = speaker.name
                    while not stop_audio.is_set():
                        block = recorder.record(numframes=4800)
                        system_audio["blocks"].append({"wall": time.time(), "phase": phase,
                            "peak": float(np.max(np.abs(block)))})
                        wav.writeframes(np.clip(block * 32767, -32768, 32767).astype('<i2').tobytes())
        except BaseException as error:
            system_audio["error"] = str(error)

    def check(name, passed, detail=None):
        checks.append({"name": name, "passed": bool(passed), "detail": detail})
        print(("PASS " if passed else "FAIL ") + name, flush=True)
        if not passed:
            raise AssertionError(name + (": " + str(detail) if detail else ""))

    try:
        if args.record_system_audio:
            audio_thread = threading.Thread(target=record_system_audio, daemon=True)
            audio_thread.start()
            wait_for(lambda: "device" in system_audio or "error" in system_audio, "system audio observer")
            check("system-audio-observer-started", "error" not in system_audio, system_audio.get("error"))
        for group, name, value in [("video", "sourceMode", "window"), ("video", "codec", "h264"),
                                   ("video", "encoderMode", "auto"), ("video", "alphaWorkflow", "false"),
                                   ("video", "resolution", "960x540"), ("video", "fps", "30"),
                                   ("video", "ffmpegPath", ""), ("audio", "source", "none"),
                                   ("audio", "includeMicrophone", "false"), ("ui", "advancedVisible", "false"),
                                   ("stream", "target", "desktop-ui-" + run_dir.name),
                                   ("stream", "room", ""), ("stream", "password", "false"),
                                   ("ui", "minimizeToTrayOnClose", "true")]:
            setting(group, name, value)
        source = subprocess.Popen([sys.executable, str(Path(__file__).resolve()), "--source-window"],
                                  creationflags=subprocess.CREATE_NO_WINDOW)
        time.sleep(1)
        env = dict(os.environ, GAME_CAPTURE_SUPPRESS_FIREWALL_WARNING="1", LOCALAPPDATA=str(run_dir))
        env.pop("QT_QPA_PLATFORM", None)
        discovery = run_dir / "local-control.json"
        pid = device.spawn([str(exe), "--local-control", "--local-control-discovery=" + str(discovery)],
                           cwd=str(exe.parent), env=env)
        session = device.attach(pid)
        observer = OBSERVER
        if args.deny_borderless_interface or args.observe_capture_compatibility:
            observer += "\nconst CAPTURE_SESSION3_UNAVAILABLE = " + json.dumps(args.deny_borderless_interface) + ";\n"
            observer += Path(__file__).with_name("capture-session-compatibility.js").read_text(encoding="utf-8")
        script = session.create_script(observer)
        def on_message(message, data):
            events.append({"phase": phase, "time": time.time(), **message.get("payload", message)})
        script.on("message", on_message)
        script.load()
        device.resume(pid)
        app = Application(backend="uia").connect(process=pid, timeout=20)
        window = application_window(pid)
        window.wait("visible", timeout=20)
        window.maximize()
        window.set_focus()
        hwnd = window.handle
        time.sleep(1)

        def named(suffix):
            return next(c for c in window.descendants() if (c.element_info.automation_id or "").endswith("." + suffix))

        def status():
            return named("statusLabel").window_text()

        def ffmpeg_status():
            return named("ffmpegStatusLabel").window_text()

        def choose_combo(combo, text):
            # Source changes and asynchronous probe results can move controls.
            # Scroll the actual control into view and re-resolve its geometry;
            # UIA focus alone does not reliably scroll Qt controls into view.
            automation_id = combo.element_info.automation_id
            # Qt's popup is a separate window. Wait for its actual option and
            # click it instead of sending navigation keys before it has focus.
            def option():
                return next((c for w in app.windows() for c in w.descendants(control_type="ListItem")
                             if c.window_text() == text and c.is_visible()), None)
            for attempt in range(3):
                previous = None
                for _ in range(40):
                    combo = next(c for c in window.descendants()
                                 if c.element_info.automation_id == automation_id)
                    rect = combo.rectangle()
                    bounds = window.rectangle()
                    if bounds.top + 35 < rect.top and rect.bottom < bounds.bottom - 25:
                        if rect == previous:
                            break
                        previous = rect
                    else:
                        previous = None
                        window.wheel_mouse_input(coords=(bounds.width() - 25, 150),
                                                 wheel_dist=2 if rect.top <= bounds.top + 35 else -2)
                    time.sleep(.2)
                else:
                    raise AssertionError("Combo not reachable: " + automation_id)
                combo.click_input()
                deadline = time.monotonic() + 2
                while time.monotonic() < deadline and option() is None:
                    time.sleep(.1)
                if option() is not None:
                    break
                window.type_keys("{ESC}")
            wait_for(lambda: option() is not None, "combo option: " + text)
            option().click_input()
            wait_for(lambda: combo.selected_text() == text, "selected combo option: " + text)

        check("sound-observers-attached", {"PlaySoundW", "MessageBeep", "Beep", "QAccessible::updateAccessibility"}
              <= {e.get("api") for e in events if e.get("kind") == "hook"})
        save_window_png(window, run_dir / "startup.png")
        phase = "source-selection"
        combo = named("sourceModeSelect")
        choose_combo(combo, "Spout2 (avatar apps)")
        wait_for(lambda: "Spout2" in status(), "Spout source status")
        choose_combo(combo, "Window")
        wait_for(lambda: status() == "Select a window to capture", "window source status")
        item = window.child_window(title_re=SOURCE_TITLE + ".*", control_type="ListItem")
        # Qt exposes only nearby rows through UI Automation. Navigate the real
        # list so a fixture below the viewport is discoverable and clickable.
        source_list = named("sourceList")
        if source_list.element_info.control_type == "ListItem":
            source_list = source_list.parent()
        center = source_list.rectangle().mid_point()
        source_list.move_mouse_input(coords=(center.x, center.y), absolute=True)
        for _ in range(80):
            if item.exists(timeout=.1):
                row = item.rectangle()
                viewport = source_list.rectangle()
                if viewport.top < row.mid_point().y < viewport.bottom:
                    break
            # Small wheel steps avoid skipping the target in this short viewport.
            win32api.mouse_event(win32con.MOUSEEVENTF_WHEEL, 0, 0, -40, 0)
            time.sleep(.1)
        else:
            raise AssertionError("Desktop capture fixture was not reachable in the source list")
        item.click_input()
        wait_for(lambda: status() == "Ready to go live", "selected window status")
        check("source-selection-enables-start", named("goLiveButton").is_enabled())
        named("refreshSourcesButton").click_input()
        check("refresh-preserves-selection", status() == "Ready to go live")

        phase = "ffmpeg-timeout"
        named("advancedToggle").click_input()
        window.wheel_mouse_input(coords=(window.rectangle().width() - 25, 150), wheel_dist=-25)
        time.sleep(.5)
        codec = named("codecSelect")
        choose_combo(codec, "AV1 (Experimental, auto fallback)")
        wait_for(lambda: "AV1" in codec.selected_text(), "AV1 codec selection")
        check("av1-selected", "AV1" in codec.selected_text(), codec.selected_text())
        wait_for(lambda: not ffmpeg_status().startswith("Checking"), "initial FFmpeg probe")
        field = named("ffmpegPathInput")

        def monitor():
            while not stop_monitor.is_set():
                value = ctypes.c_size_t()
                started = time.perf_counter()
                ok = user32.SendMessageTimeoutW(hwnd, 0, 0, 0, 2, 250, ctypes.byref(value))
                samples.append({"phase": phase, "responsive": bool(ok),
                                "elapsedMs": (time.perf_counter() - started) * 1000})
                stop_monitor.wait(.05)

        monitor_thread = threading.Thread(target=monitor)
        monitor_thread.start()
        started = time.perf_counter()
        field.set_edit_text(str(helper))
        check("path-edit-does-not-wait-for-probe", time.perf_counter() - started < 1.5)
        time.sleep(.5)
        control = json.loads(discovery.read_text(encoding="utf-8-sig"))
        request = urllib.request.Request(control["base_url"] + "/diagnostics",
                                         headers={"Authorization": "Bearer " + control["token"]})
        started = time.perf_counter()
        with urllib.request.urlopen(request, timeout=8) as response:
            json.loads(response.read())
        check("diagnostics-do-not-wait-for-settings-probe", time.perf_counter() - started < 1.5)
        wait_for(lambda: "timed out" in ffmpeg_status(), "FFmpeg timeout displayed")
        check("failed-probe-is-not-presented-as-usable", "Using" not in ffmpeg_status())

        phase = "ffmpeg-failed-start"
        # Force a fresh probe, then start while settings validation owns the
        # probe mutex. A cached timeout would not expose a blocking preflight.
        startup_helper = run_dir / "slow-ffmpeg-startup.exe"
        shutil.copy2(helper, startup_helper)
        field.set_edit_text(str(startup_helper))
        time.sleep(.5)
        named("goLiveButton").invoke()
        wait_for(lambda: "timed out" in status(), "startup failure status")
        wait_for(lambda: named("goLiveButton").is_enabled(), "start controls restored")
        check("failed-start-restores-editing", named("ffmpegPathInput").is_enabled())
        save_window_png(window, run_dir / "failed-start.png")

        phase = "ffmpeg-stale-result"
        field.set_edit_text("")
        wait_for(lambda: "Using" in ffmpeg_status(), "bundled FFmpeg restored")
        # A different executable path avoids the previous probe's cache entry.
        second_helper = run_dir / "slow-ffmpeg.exe"
        shutil.copy2(helper, second_helper)
        field.set_edit_text(str(second_helper))
        time.sleep(.5)
        field.set_edit_text("")
        wait_for(lambda: "Using" in ffmpeg_status(), "new path wins over old probe")
        check("stale-timeout-does-not-replace-current-result", "timed out" not in ffmpeg_status()
              and str(second_helper) not in ffmpeg_status())

        phase = "ffmpeg-no-longer-needed"
        third_helper = run_dir / "slow-ffmpeg-two.exe"
        shutil.copy2(helper, third_helper)
        field.set_edit_text(str(third_helper))
        time.sleep(.5)
        choose_combo(codec, "H.264 (Compatibility)")
        wait_for(lambda: "H.264" in codec.selected_text(), "return to H.264")
        time.sleep(3.5)
        check("unused-probe-cannot-overwrite-h264-status", ffmpeg_status().startswith("Needed for"))
        stop_monitor.set()
        monitor_thread.join(timeout=2)
        streak = maximum = 0
        for sample in samples:
            streak = 0 if sample["responsive"] else streak + 1
            maximum = max(maximum, streak)
        check("window-responsive-during-probes-and-startup", maximum < 2, {"maxConsecutiveTimeouts": maximum})

        phase = "gui-streaming"
        choose_combo(codec, "VP9 (OBS Alpha Preview, auto fallback)")
        wait_for(lambda: "VP9" in codec.selected_text(), "VP9 before clearing path")
        field.set_edit_text("")
        # Exercise both the ordinary startup and successful external-FFmpeg
        # preflight through the GUI, with actual browser decoding at each stop.
        stream_id = "desktop-ui-" + run_dir.name
        for selected_codec, label in [("H.264", "H.264 (Compatibility)"),
                                      ("VP9", "VP9 (OBS Alpha Preview, auto fallback)")]:
            choose_combo(codec, label)
            wait_for(lambda: selected_codec in codec.selected_text(), selected_codec + " selected")
            if selected_codec == "VP9":
                wait_for(lambda: "Using" in ffmpeg_status(), "working FFmpeg before start")
            capture_event_start = len(events)
            named("goLiveButton").invoke()
            wait_for(lambda: status().startswith("LIVE"), selected_codec + " live", timeout=30)
            # Use the advertised identity. VDO.Ninja treats a literal hyphen in
            # a viewer URL differently from the normalized publisher ID.
            wait_for(lambda: named("shareLinkLabel").window_text().startswith("https://vdo.ninja/"),
                     "live share link")
            link = urllib.parse.urlsplit(named("shareLinkLabel").window_text())
            viewer_id = urllib.parse.parse_qs(link.query).get("view", [""])[0]
            check(selected_codec + "-share-link-stream-id", viewer_id == stream_id.replace("-", "_"))
            viewer = subprocess.run(["node", str(Path(__file__).with_name("desktop-ui-viewer.js")),
                                     viewer_id, str(run_dir / selected_codec.replace(".", ""))],
                                    capture_output=True, text=True, timeout=85,
                                    creationflags=subprocess.CREATE_NO_WINDOW)
            print(viewer.stdout, flush=True)
            check(selected_codec + "-gui-start-decodes-in-browser", viewer.returncode == 0, viewer.stderr)
            save_window_png(window, run_dir / (selected_codec + "-live.png"))
            if args.deny_borderless_interface or args.observe_capture_compatibility:
                capture_events = events[capture_event_start:]
                sessions = [e for e in capture_events if e.get("kind") == "capture_session_created"]
                check(selected_codec + "-packaged-capture-process-observed",
                      bool(sessions) and all(Path(e["publisher"]).resolve() == exe for e in sessions), sessions)
                queries = [e for e in capture_events if e.get("kind") == "capture_session3_query"]
                check(selected_codec + "-capture-session-interface-observed", bool(queries), queries)
                if args.deny_borderless_interface:
                    check(selected_codec + "-unsupported-border-interface-survives",
                          all(e.get("denied") and e.get("hresult") == -2147467262 for e in queries))
                    check(selected_codec + "-unsupported-border-property-not-called",
                          not any(e.get("kind") == "capture_border_preference" for e in capture_events))
                else:
                    check(selected_codec + "-supported-border-preference-preserved",
                          any(e.get("kind") == "capture_border_preference" and e.get("required") == 0 for e in capture_events))
                check(selected_codec + "-unpackaged-border-consent-skipped",
                      not any(e.get("kind") == "capture_border_access_requested" for e in events))
            named("goLiveButton").invoke()
            wait_for(lambda: status() == "Stopped"
                     and named("goLiveButton").is_enabled(), selected_codec + " stopped", timeout=20)
            check(selected_codec + "-gui-stop-restores-settings", codec.is_enabled())

        phase = "background-source-disappears"
        window.wheel_mouse_input(coords=(window.rectangle().width() - 25, 150), wheel_dist=30)
        source.terminate()
        source.wait(timeout=5)
        wait_for(lambda: status() == "Select a window to capture", "automatic source removal")
        check("source-removal-disables-start", not named("goLiveButton").is_enabled())
        time.sleep(4)
        check("ordinary-workflows-request-no-sounds", not any(e.get("kind") == "sound" for e in events))
        save_window_png(window, run_dir / "stopped.png")
        check("ordinary-workflows-request-no-system-alerts", not any(e.get("event") == 2 for e in events))
        check("status-accessibility-announcements-preserved", any(e.get("event") == 0x80d0 for e in events))

        phase = "close-to-tray"
        tray = next(e for e in events if e.get("kind") == "tray_handle")
        for _ in range(2):
            window.close()
            wait_for(lambda: not user32.IsWindowVisible(hwnd), "window hides to tray")
            time.sleep(.75)  # Include shell notification audio in loopback coverage.
            # Deliver the same shell notification as activating this tray icon.
            user32.PostMessageW(int(tray["hwnd"], 16), tray["callback"], 0, (tray["id"] << 16) | 0x400)
            wait_for(lambda: bool(user32.IsWindowVisible(hwnd)), "tray activation restores window")
            time.sleep(.75)
        reminders = [e for e in events if e.get("kind") == "tray" and e.get("message")]
        check("tray-workflows-request-no-notification-balloons", len(reminders) == 0, reminders)
        check("tray-workflows-request-no-sounds", not any(e.get("kind") == "sound" for e in events))
        check("observer-had-no-errors", not any(e.get("type") == "error" for e in events))

        phase = "quit-during-probe"
        window.wheel_mouse_input(coords=(window.rectangle().width() - 25, 150), wheel_dist=-25)
        time.sleep(.5)
        choose_combo(codec, "AV1 (Experimental, auto fallback)")
        wait_for(lambda: "AV1" in codec.selected_text(), "AV1 before quit")
        last_helper = run_dir / "slow-ffmpeg-on-quit.exe"
        shutil.copy2(helper, last_helper)
        named("ffmpegPathInput").set_edit_text(str(last_helper))
        time.sleep(.5)
        process_handle = win32api.OpenProcess(win32con.SYNCHRONIZE | win32con.PROCESS_QUERY_INFORMATION, False, pid)
        try:
            window.set_focus()
            window.menu_select("File->Quit")
            exited = win32event.WaitForSingleObject(process_handle, 8000) == win32con.WAIT_OBJECT_0
            exit_code = win32process.GetExitCodeProcess(process_handle)
            check("quit-during-probe-finishes-without-crash", exited and exit_code == 0, {"exited": exited, "exitCode": exit_code})
        finally:
            process_handle.Close()
    except BaseException as error:
        failure = str(error)
        try:
            save_window_png(window, run_dir / "failure.png")
        except Exception:
            pass
        raise
    finally:
        stop_monitor.set()
        stop_audio.set()
        if monitor_thread:
            monitor_thread.join(timeout=2)
        if audio_thread:
            audio_thread.join(timeout=3)
            required_phases = {"startup", "ffmpeg-failed-start", "gui-streaming",
                               "background-source-disappears", "close-to-tray", "quit-during-probe"}
            observed_phases = {block["phase"] for block in system_audio["blocks"]}
            system_audio["missingPhases"] = sorted(required_phases - observed_phases)
            system_audio["complete"] = (not system_audio["missingPhases"] and
                                        not audio_thread.is_alive() and "error" not in system_audio)
            if not system_audio["complete"]:
                failure = failure or "System audio observation was incomplete"
        if pid:
            try:
                device.kill(pid)
            except frida.ProcessNotFoundError:
                pass
        if source and source.poll() is None:
            source.terminate()
            source.wait(timeout=5)
        restore(SETTINGS_KEY, saved)
        restored = snapshot(SETTINGS_KEY) == saved
        report = {"ok": failure is None and restored, "error": failure, "publisher": str(exe),
                  "sha256": hashlib.sha256(exe.read_bytes()).hexdigest(), "settingsRestored": restored,
                  "checks": checks, "events": events, "responsiveness": samples,
                  "systemAudio": system_audio if args.record_system_audio else None}
        (run_dir / "results.json").write_text(json.dumps(report, indent=2), encoding="utf-8")
        print("Desktop workflow report: " + str(run_dir / "results.json"), flush=True)
        if not restored:
            raise RuntimeError("Settings were not restored")
        if args.record_system_audio and not system_audio.get("complete"):
            raise RuntimeError("System audio observation was incomplete")


if __name__ == "__main__":
    if "--source-window" in sys.argv:
        source_window()
    else:
        main()
