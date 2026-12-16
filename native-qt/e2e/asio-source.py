"""Independent Windows playback source for the local ASIO receiver journey."""
import argparse
import ctypes
import gc
import os
from pathlib import Path
import time
import tkinter as tk
import numpy as np

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('backend', choices=['jack', 'output'])
parser.add_argument('--device', type=int, help='Explicit PortAudio playback index for a wired loopback')
args = parser.parse_args()
if args.backend == 'jack':
    import jack
    client = jack.Client('gc_reference', no_start_server=True)
    rate = client.samplerate
    ports = [client.outports.register('tone%d' % n) for n in range(1, 9)]
else:
    import sounddevice as sd
    assert args.device is not None
    rate = 48000

# A smooth 200 ms dip every two seconds coincides with the white video flash.
# The rest is phase-continuous, including across buffer and cycle boundaries.
t = np.arange(rate * 2) / rate
env = 1 - .75 * np.clip(np.minimum(t, .2 - t) / .01, 0, 1)
tones = [300, 500, 700, 90, 1100, 1300, 1700, 1900]
pcm = (.08 * env * np.sin(np.outer(tones, 2 * np.pi * t))).astype('float32')
pcm = np.tile(pcm, 2)
offset = 0
xruns = 0
if args.backend == 'jack':
    @client.set_process_callback
    def render(n):
        global offset
        for ch, port in enumerate(ports):
            port.get_array()[:] = pcm[ch, offset:offset+n]
        offset = (offset + n) % (2 * rate)

    @client.set_xrun_callback
    def missed_period(delay):
        global xruns
        xruns += 1
else:
    def write(out, n, timing, status):
        global offset, xruns
        if status:
            xruns += 1
        out[:] = pcm[:2, offset:offset+n].T
        offset = (offset + n) % (2 * rate)

    client = sd.OutputStream(device=args.device, samplerate=rate, channels=2, callback=write)

window = tk.Tk()
window.title('Game Capture ASIO Reference')
window.geometry('640x360+20+20')
label = tk.Label(window, fg='#777777', font=('Arial', 18))
label.pack(fill='both', expand=True)
connected = False
last = None
stop = Path(os.environ["LOCALAPPDATA"]) / "stop-reference"

def update():
    global last, connected
    if stop.exists():
        window.destroy()
        return
    # Keep the capture moving, including between markers.
    position = offset
    label.configure(text='ASIO reference  /  %d Hz  /  %04d ms' % (rate, position * 1000 // rate))
    flash = position < rate * .2
    if flash != last:
        label.configure(bg='white' if flash else '#101010')
        last = flash
        if flash:
            # Distinguish a late reference repaint from a missing received
            # frame. This timestamps the request, not physical presentation.
            print('source xruns', xruns, 'flash request ms', time.time_ns() // 1000000,
                  'phase ms', round(position * 1000 / rate, 2), flush=True)
    if args.backend == 'jack' and not connected:
        inputs = client.get_ports(r'^[Gg]ame-[Cc]apture[^:]*:in[1-8]$', is_input=True)
        if len(inputs) == len(ports):
            for output, target in zip(ports, sorted(inputs, key=lambda p: p.name)):
                client.connect(output, target)
            print('Connected', [p.name for p in inputs], flush=True)
            connected = True
    window.after(10 if connected or args.backend != 'jack' else 50, update)

gc.disable()
ctypes.windll.winmm.timeBeginPeriod(1)
# Only request wakefulness while measuring the local reference window.
ctypes.windll.kernel32.SetThreadExecutionState(0x80000003)
try:
    with client:
        update()
        print('SIX_CHANNEL_SOURCE_READY', flush=True)
        window.mainloop()
finally:
    ctypes.windll.kernel32.SetThreadExecutionState(0x80000000)
    ctypes.windll.winmm.timeEndPeriod(1)
