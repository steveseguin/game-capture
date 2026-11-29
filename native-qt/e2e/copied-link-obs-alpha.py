"""Publish from the packaged GUI and open its clipboard URL in an isolated OBS Browser Source."""
import argparse
import hashlib
import importlib.util
import json
import os
import re
import subprocess
import sys
import time
import uuid
from pathlib import Path
from urllib.parse import parse_qs, urlsplit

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


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--publisher", type=Path, required=True)
    parser.add_argument("--obs", type=Path, required=True)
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
            ("output", "protocol", "vdo"), ("ui", "advancedVisible", "false")]:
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
        app = subprocess.Popen([str(exe)], cwd=exe.parent, env=dict(os.environ, LOCALAPPDATA=str(output),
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
        subprocess.run(["node", str(HERE / "obs-browser-alpha-composite.js"), str(args.obs.resolve()),
                        str(output), str(exe.parent / "ffmpeg/bin/ffmpeg.exe")],
                       input=link, text=True, check=True, timeout=240)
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
