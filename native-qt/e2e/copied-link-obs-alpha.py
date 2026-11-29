"""Publish from the packaged GUI and open its clipboard URL in an isolated OBS Browser Source."""
import argparse
import hashlib
import importlib.util
import json
import os
import re
import subprocess
import sys
import threading
import time
import uuid
from pathlib import Path
from urllib.parse import parse_qs, urlsplit
from urllib.request import Request, urlopen

import win32clipboard
from pywinauto import Desktop

HERE = Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location("desktop_workflow", HERE / "desktop-ui-e2e.py")
desktop = importlib.util.module_from_spec(spec)
spec.loader.exec_module(desktop)


def source_window(title):
    import tkinter as tk
    root = tk.Tk()
    root.title(title)
    root.geometry("640x360+10+10")
    root.wm_attributes("-transparentcolor", "#ff0000")
    canvas = tk.Canvas(root, bg="#ff0000", highlightthickness=0)
    canvas.pack(fill=tk.BOTH, expand=True)
    canvas.create_rectangle(0, 0, 320, 360, fill="#2060ff", outline="")
    root.mainloop()


def record_playback(discovery, report, done):
    samples = report["playback"] = []
    while not done.wait(2):
        try:
            control = json.loads(discovery.read_text(encoding="utf-8"))
            req = Request(control["base_url"] + "/diagnostics",
                          headers={"Authorization": "Bearer " + control["token"]})
            with urlopen(req, timeout=2) as response:
                diagnostics = json.load(response)
            sample = {k: diagnostics["video"].get(k) for k in
                      ("packed_alpha", "active_encoder", "frames_captured", "frames_sent")}
            sample["peers"] = [{k: peer.get(k) for k in ("last_connection_state", "alpha_receive_mode")}
                               for peer in diagnostics.get("peers", [])]
            samples.append(sample)
        except (OSError, ValueError, KeyError):
            continue


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--publisher", type=Path, required=True)
    receiver = parser.add_mutually_exclusive_group(required=True)
    receiver.add_argument("--obs", type=Path)
    receiver.add_argument("--browser", choices=("chrome", "msedge"))
    parser.add_argument("--software-webgl", action="store_true", help="Request the ANGLE WARP renderer in portable OBS")
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--sender", type=Path, help="Use a Spout checker sender instead of the layered window")
    args = parser.parse_args()
    exe, output = args.publisher.resolve(), args.output.resolve()
    assert (exe.parent / "platforms/qwindows.dll").is_file()
    output.mkdir(parents=True, exist_ok=False)
    stream = "gcobs" + uuid.uuid4().hex
    title = "Alpha QA " + uuid.uuid4().hex
    settings = desktop.snapshot(desktop.SETTINGS_KEY)
    processes = []
    report = {"passed": False, "source": "spout" if args.sender else "window",
              "publisherSha256": hashlib.sha256(exe.read_bytes()).hexdigest()}
    try:
        for group, key, value in [
            ("video", "sourceMode", report["source"]), ("video", "codec", "h264"),
            ("video", "encoderMode", "software"), ("video", "alphaTransport", "browser"),
            ("video", "alphaWorkflow", "true"), ("video", "spoutPremultiplied", "false"),
            ("video", "resolution", "640x360"), ("video", "fps", "30"),
            ("video", "ffmpegOptions", ""), ("video", "ffmpegPath", ""),
            ("audio", "source", "none"), ("audio", "includeMicrophone", "false"),
            ("stream", "target", stream), ("stream", "room", ""), ("stream", "password", "false"),
            ("output", "protocol", "vdo"), ("ui", "advancedVisible", "false"),
            ("ui", "minimizeToTrayOnClose", "false")]:
            desktop.setting(group, key, value)
        if args.sender:
            cmd = [str(args.sender.resolve()), "--name=" + title, "--pattern=alpha-checker",
                   "--width=640", "--height=360", "--fps=30", "--duration-ms=240000"]
        else:
            cmd = [sys.executable, __file__, "--window", title]
        source = subprocess.Popen(cmd)
        processes.append(source)
        if not args.sender:
            Desktop(backend="win32").window(title=title).wait("visible", timeout=10)
        else:
            time.sleep(2)
        assert source.poll() is None, "Source exited before publishing"
        discovery = output / "control.json"
        app = subprocess.Popen([str(exe), "--local-control", "--local-control-port=0",
                                "--local-control-discovery=" + str(discovery)], cwd=exe.parent, env=dict(os.environ, LOCALAPPDATA=str(output),
                               GAME_CAPTURE_SUPPRESS_FIREWALL_WARNING="1"))
        processes.append(app)
        window = desktop.application_window(app.pid)
        window.maximize()

        def named(suffix):
            return next((c for c in window.descendants() if
                         (c.element_info.automation_id or "").endswith("." + suffix)), None)

        def available(suffix):
            control = named(suffix)
            return control is not None and control.is_enabled() and control.is_visible()

        desktop.wait_for(lambda: available("refreshSourcesButton"), "source list controls")
        named("refreshSourcesButton").invoke()
        item = window.child_window(title_re=".*" + re.escape(title) + ".*", control_type="ListItem")
        item.wait("exists", timeout=25)
        item.select()
        desktop.wait_for(lambda: available("goLiveButton"), "source selected")
        named("goLiveButton").invoke()
        desktop.wait_for(lambda: available("shareCopyButton"), "Copy Link available", timeout=40)
        named("shareCopyButton").invoke()

        def copied_url():
            try:
                win32clipboard.OpenClipboard()
                try:
                    url = win32clipboard.GetClipboardData(win32clipboard.CF_UNICODETEXT)
                finally:
                    win32clipboard.CloseClipboard()
                return url if parse_qs(urlsplit(url).query).get("view") == [stream] else None
            except Exception:
                return None

        desktop.wait_for(copied_url, "newly published stream on clipboard")
        link = copied_url()
        receiver_command = (["node", str(HERE / "copied-link-chrome-alpha.js"), args.browser] if args.browser else
                            ["node", str(HERE / "obs-browser-alpha-composite.js"), str(args.obs.resolve()),
                             str(output), str(exe.parent / "ffmpeg/bin/ffmpeg.exe")])
        if args.obs and args.software_webgl:
            receiver_command.append("--software-webgl")
        done = threading.Event()
        observer = threading.Thread(target=record_playback, args=(discovery, report, done))
        observer.start()
        try:
            subprocess.run(receiver_command, input=link, text=True, check=True, timeout=240)
        finally:
            done.set()
            observer.join()
        named("goLiveButton").invoke()
        desktop.wait_for(lambda: available("sourceModeSelect"), "stream stopped")
        window.close()
        app.wait(15)
        assert app.returncode == 0
        report["passed"] = True
    except Exception as error:
        report["error"] = str(error)
        raise
    finally:
        for child in reversed(processes):
            if child.poll() is None:
                child.terminate()
                child.wait(10)
        desktop.restore(desktop.SETTINGS_KEY, settings)
        (output / "result.json").write_text(json.dumps(report, indent=2), encoding="utf-8")


if __name__ == "__main__":
    if len(sys.argv) == 3 and sys.argv[1] == "--window":
        source_window(sys.argv[2])
    else:
        main()
