"""Drive DOSBox's actual keyboard through an isolated X display.

The guest asks for each key over COM1 only when its observation is ready.
This exercises IRQ1 even when an application owns its keyboard interrupt.
"""
import ctypes
import ctypes.util
import json
import os
import select
import shutil
import socket
import struct
import subprocess
import time


class PhysicalKeyboard:
    def __init__(self, directory, screenshots=False, desktop_size=(1280,1024)):
        self.directory = directory
        self.screenshots = screenshots
        self.desktop_size = desktop_size
        self.captures = []
        self.server = socket.socket()
        self.server.bind(('127.0.0.1', 0))
        self.server.listen(1)
        self.port = self.server.getsockname()[1]
        self.client = None
        self.disconnected = False
        self.pending = b''
        self.display = None
        self.xvfb = None
        self.log = None
        self.requests = []
        self.mouse_step = 0

    def __enter__(self):
        try:
            assert shutil.which('Xvfb'), 'Physical keyboard tests require Xvfb'
            x11 = ctypes.util.find_library('X11')
            xtst = ctypes.util.find_library('Xtst')
            assert x11 and xtst, 'Physical keyboard tests require libX11 and libXtst'
            if self.screenshots:
                assert shutil.which('import'), 'Screenshots require ImageMagick import'
                (self.directory / 'screenshots').mkdir()
                (self.directory / 'SCREEN.KEY').touch()
            self.x = ctypes.CDLL(x11)
            self.t = ctypes.CDLL(xtst)
            self.x.XOpenDisplay.argtypes = [ctypes.c_char_p]
            self.x.XOpenDisplay.restype = ctypes.c_void_p
            self.x.XCloseDisplay.argtypes = [ctypes.c_void_p]
            self.x.XStringToKeysym.argtypes = [ctypes.c_char_p]
            self.x.XStringToKeysym.restype = ctypes.c_ulong
            self.x.XKeysymToKeycode.argtypes = [ctypes.c_void_p, ctypes.c_ulong]
            self.x.XKeysymToKeycode.restype = ctypes.c_uint
            self.x.XSync.argtypes = [ctypes.c_void_p, ctypes.c_int]
            self.x.XGetInputFocus.argtypes = [ctypes.c_void_p, ctypes.POINTER(ctypes.c_ulong),
                                             ctypes.POINTER(ctypes.c_int)]
            self.x.XMoveWindow.argtypes = [ctypes.c_void_p, ctypes.c_ulong, ctypes.c_int, ctypes.c_int]
            self.t.XTestFakeKeyEvent.argtypes = [ctypes.c_void_p, ctypes.c_uint, ctypes.c_int, ctypes.c_ulong]
            self.t.XTestFakeMotionEvent.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_ulong]
            self.t.XTestFakeRelativeMotionEvent.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_int, ctypes.c_ulong]
            self.t.XTestFakeButtonEvent.argtypes = [ctypes.c_void_p, ctypes.c_uint, ctypes.c_int, ctypes.c_ulong]
            self.log = (self.directory / 'xvfb.log').open('wb')
            # Servers that start together can choose the same display number;
            # the loser exits before or just after it reports that number.
            for attempt in range(5):
                r, w = os.pipe()
                try:
                    self.xvfb = subprocess.Popen(
                        ['Xvfb', '-displayfd', str(w), '-screen', '0',
                         (f'{self.desktop_size[0]}x{self.desktop_size[1]}x24'
                          if self.screenshots else '800x600x24'),
                         '-nolisten', 'tcp'],
                        pass_fds=(w,), stdout=self.log, stderr=self.log)
                    os.close(w)
                    w = None
                    # The number and its newline are separate writes. Closing
                    # the pipe between them is fatal to the server.
                    number = b''
                    while not number.endswith(b'\n'):
                        assert select.select([r], [], [], 5)[0], 'Xvfb did not start'
                        part = os.read(r, 32)
                        if not part:
                            break
                        number += part
                    self.name = ':' + number.decode().strip()
                finally:
                    os.close(r)
                    if w is not None:
                        os.close(w)
                try:
                    self.xvfb.wait(0.2)
                except subprocess.TimeoutExpired:
                    break
            # displayfd can become readable before XOpenDisplay accepts a
            # connection when several isolated guests start at once.
            deadline = time.monotonic() + 2
            while not self.display:
                assert self.xvfb.poll() is None, (
                    f'Xvfb exited with {self.xvfb.returncode}; '
                    f'see {self.directory / "xvfb.log"}')
                self.display = self.x.XOpenDisplay(self.name.encode())
                if self.display:
                    break
                assert time.monotonic() < deadline, (
                    f'Cannot open private X display {self.name}; '
                    f'see {self.directory / "xvfb.log"}')
                time.sleep(.05)
            (self.directory / 'IRQ.KEY').touch()
            return self
        except BaseException:
            self.__exit__(None, None, None)
            raise

    @property
    def config(self):
        return (f'\n[serial]\nserial1=nullmodem server:127.0.0.1 port:{self.port} transparent:1\n'
                + ('\n[sdl]\nshowmenu=false\n' if self.screenshots else ''))

    def capture(self, key):
        """Observe SDL scanout after the guest settles, before sending a key.

        Capture the focused emulator window, excluding the X root/background.
        No screenshot hotkey is injected into the application under test.
        """
        window, revert = ctypes.c_ulong(), ctypes.c_int()
        self.x.XGetInputFocus(self.display, ctypes.byref(window), ctypes.byref(revert))
        assert window.value > 1, 'DOSBox has no focused window to capture'
        # A 132-column mode can grow past the root when the old 80-column
        # window keeps its centered origin. Move it before observing scanout.
        self.x.XMoveWindow(self.display, window.value, 0, 0)
        self.x.XSync(self.display, 0)
        # XSync completes the move, not SDL's repaint of newly exposed areas.
        # Let the emulator process the expose event before sampling scanout.
        time.sleep(.15)
        relative = f'screenshots/step-{len(self.captures):03d}.png'
        subprocess.run(['import', '-display', self.name, '-window', str(window.value),
                        str(self.directory / relative)], check=True, timeout=5,
                       capture_output=True)
        header = (self.directory / relative).read_bytes()[:24]
        assert header[:8] == b'\x89PNG\r\n\x1a\n', 'Window capture is not PNG'
        width, height = struct.unpack('>II', header[16:24])
        self.captures.append({'file': relative, 'before_key': key,
                              'width': width, 'height': height})

    def event(self, name, pressed):
        code = self.x.XKeysymToKeycode(self.display, self.x.XStringToKeysym(name.encode()))
        assert code, f'Unknown physical key {name}'
        assert self.t.XTestFakeKeyEvent(self.display, code, pressed, 0)
        self.x.XSync(self.display, 0)

    def poll(self):
        if self.disconnected:
            time.sleep(.05)
            return
        peer = self.client or self.server
        if not select.select([peer], [], [], .05)[0]:
            return
        if self.client is None:
            self.client, _ = self.server.accept()
            return
        try:
            data = self.client.recv(128)
        except ConnectionResetError:
            # DOSBox can reset COM1's socket after the last key exits DOS.
            # The runner still requires a zero exit and a fresh DONE.TXT.
            data = b''
        if not data:
            self.disconnected = True
            assert not self.pending, 'Guest disconnected midway through an input request'
            return
        self.pending += data
        while len(self.pending) >= 2:
            key, = struct.unpack('<H', self.pending[:2])
            self.requests.append(key)
            self.pending = self.pending[2:]
            if self.screenshots:
                self.capture(key)
            if key == 0xffff:
                assert self.screenshots, 'Guest requested a screenshot without --screenshots'
                self.client.sendall(b'\xa5')
                continue
            if key == 0xfffe:
                path=next(p for p in self.directory.iterdir() if p.name.upper()=='MOUSE.JSN')
                move=json.loads(path.read_text())[self.mouse_step]
                self.mouse_step+=1
                if move.get('relative'):
                    for _ in range(move.get('repeat',1)):
                        assert self.t.XTestFakeRelativeMotionEvent(self.display,move['x'],move['y'],0)
                        self.x.XSync(self.display,0)
                        time.sleep(.04)
                else:
                    assert self.t.XTestFakeMotionEvent(self.display,-1,move['x'],move['y'],0)
                    self.x.XSync(self.display,0)
                time.sleep(.2)
                if move.get('click',True):
                    for pressed in (1,0):
                        assert self.t.XTestFakeButtonEvent(self.display,1,pressed,0)
                        self.x.XSync(self.display,0)
                        time.sleep(.15)
                self.client.sendall(b'\xa5')
                continue
            names = {0x50: 'Down', 0x48: 'Up', 0x47: 'Home', 0x4f: 'End',
                     0x4b: 'Left', 0x4d: 'Right', 0x53: 'Delete', 0x0e: 'BackSpace',
                     0x3c: 'F2', 0x3d: 'F3', 0x1c: 'Return', 0x01: 'Escape',
                     0x21: 'f', 0x2d: 'x', 0x22: 'g', 0x12: 'e',
                     0x18: 'o', 0x20: 'd', 0x0f: 'Tab',
                     0x1e: 'a', 0x30: 'b', 0x2e: 'c', 0x39: 'space',
                     0x2c: 'z', 0x23: 'h', 0x31: 'n', 0x1f: 's',
                     0x16: 'u', 0x28: 'apostrophe',
                     0x1a: 'bracketleft', 0x1b: 'bracketright'}
            name = names[key >> 8]
            alt = key in (0x2100, 0x2d00, 0x1800)
            if alt:
                self.event('Alt_L', True)
            self.event(name, True)
            time.sleep(.06)  # Make and break must remain distinct guest events.
            self.event(name, False)
            if alt:
                self.event('Alt_L', False)
            self.client.sendall(b'\xa5')

    def __exit__(self, *_):
        (self.directory / 'physical-keys.json').write_text(json.dumps(self.requests)+'\n')
        if self.screenshots:
            (self.directory / 'screenshots.json').write_text(json.dumps(self.captures, indent=2)+'\n')
        if self.display:
            self.x.XCloseDisplay(self.display)
        if self.xvfb:
            self.xvfb.terminate()
            try:
                self.xvfb.wait(timeout=3)
            except subprocess.TimeoutExpired:
                self.xvfb.kill()
                self.xvfb.wait()
        if self.client:
            self.client.close()
        self.server.close()
        if self.log:
            self.log.close()
