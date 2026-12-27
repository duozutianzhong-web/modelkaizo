# A program in a window of its own, as after a double click, read and answered like by someone who sits in front of it.
# On Windows this runs as a program itself, because a process can look into one console only: window.py COMMAND SEEN ANSWER SEEN ANSWER ... SEEN
# or window.py close PROCESS_ID, which closes its window as the cross in the corner does and waits until the program is gone.
# Prints the process id and then all that was on the screen; the program goes on. Exits with 1 if something did not appear within a minute.
import os, re, signal, subprocess, sys, time

def plain(s): return re.sub(r'([^\x00-\x7f])\1', r'\1', re.sub(r'\s', '', s))  # a console may keep a wide letter twice, once for each of its cells
def talk(screen, type_in, alive, steps):  # returns the whole text and whether everything came
    typed = before = None
    for i, step in enumerate(steps):
        if i % 2: before = screen(); typed = step + '\r'; type_in(typed); continue
        for n in range(600):
            text = screen(); seen = plain(step) in plain(text)
            if seen or not alive(): break
            if typed and n in (50, 150, 300) and text == before: type_in(typed)  # nothing at all came of it: on a slow machine choice.exe was not listening yet and threw it away
            time.sleep(0.1)
        if not seen: return f'{text}\nnot seen: {step}', False
    return text, True

if os.name == 'nt':
    import ctypes; from ctypes import wintypes as w
    class Key(ctypes.Structure): _fields_ = [('type', w.WORD), ('down', w.BOOL), ('repeat', w.WORD), ('key', w.WORD), ('scan', w.WORD), ('char', w.WCHAR), ('state', w.DWORD)]
    class Info(ctypes.Structure): _fields_ = [('width', w.SHORT), ('height', w.SHORT), ('x', w.SHORT), ('y', w.SHORT), ('colours', w.WORD), ('window', w.SMALL_RECT), ('most', w._COORD)]

def window(command, steps):  # returns a function that ends the program, or closes its window if told so, the text on the screen, and whether everything came
    if os.name == 'nt':
        r = subprocess.run([sys.executable, os.path.abspath(__file__), command, *steps], capture_output=True, encoding='utf-8'); pid, _, text = r.stdout.partition('\n')
        def end(close=False):
            e = subprocess.run([sys.executable, os.path.abspath(__file__), 'close', pid] if close else ['taskkill', '/T', '/F', '/PID', pid], capture_output=True, encoding='utf-8', errors='replace')
            if close and e.returncode: raise RuntimeError('the window does not close: ' + e.stdout + e.stderr)
        return end, text + r.stderr, r.returncode == 0
    import pty, select
    ours, theirs = pty.openpty(); p = subprocess.Popen(command, stdin=theirs, stdout=theirs, stderr=theirs, start_new_session=True); os.close(theirs); got = b''
    def screen():
        nonlocal got
        try:
            while select.select([ours], [], [], 0)[0]: got += os.read(ours, 65536)
        except OSError: pass  # it has closed the window
        return got.decode(errors='replace')
    text, ok = talk(screen, lambda s: os.write(ours, s.encode()), lambda: p.poll() is None, steps)
    def end(close=False): os.killpg(p.pid, signal.SIGHUP if close else signal.SIGKILL); p.wait(); os.close(ours)
    return end, text, ok

if __name__ == '__main__':
    k = ctypes.WinDLL('kernel32', use_last_error=True); k.CreateFileW.restype = w.HANDLE; sys.stdout.reconfigure(encoding='utf-8')
    if sys.argv[1] == 'close':
        pid = int(sys.argv[2]); k.OpenProcess.restype = k.GetConsoleWindow.restype = w.HWND; program = w.HANDLE(k.OpenProcess(0x100000, False, pid)); k.FreeConsole()
        if not k.AttachConsole(pid): sys.exit('it has no window')
        k.SetConsoleCtrlHandler(None, True); shown = k.GetConsoleWindow(); k.FreeConsole()  # out of it, so as not to be ended with it
        u = ctypes.WinDLL('user32'); u.GetAncestor.restype = w.HWND; frame = w.HWND(u.GetAncestor(w.HWND(shown), 3)); name = ctypes.create_unicode_buffer(99); u.GetClassNameW(frame, name, 99)  # the one with the cross: with Windows Terminal it belongs to another program
        sent = u.PostMessageW(frame, 0x10, None, None); sys.exit(f'{name.value} {shown} {frame.value} {sent}' if k.WaitForSingleObject(program, 60000) else 0)
    p = subprocess.Popen(sys.argv[1], creationflags=subprocess.CREATE_NEW_CONSOLE, stdin=None, close_fds=True); print(p.pid)
    k.FreeConsole()
    for _ in range(100):
        if k.AttachConsole(p.pid): break
        time.sleep(0.1)
    out, keys = (w.HANDLE(k.CreateFileW(name, 0xC0000000, 3, None, 3, 0, None)) for name in ('CONOUT$', 'CONIN$')); n = w.DWORD()
    def screen():
        i = Info(); k.GetConsoleScreenBufferInfo(out, ctypes.byref(i)); b = ctypes.create_unicode_buffer(i.width + 1); r = ''
        for y in range(i.y + 1): k.ReadConsoleOutputCharacterW(out, b, i.width, w._COORD(0, y), ctypes.byref(n)); r += b[:n.value].rstrip() + '\n'
        return r
    def type_in(s):
        time.sleep(1)  # choice.exe throws away what was typed before it listens
        for c in s: k.WriteConsoleInputW(keys, ctypes.byref(Key(1, True, 1, 13 if c == '\r' else 0, 0, c, 0)), 1, ctypes.byref(n))
    text, ok = talk(screen, type_in, lambda: p.poll() is None, sys.argv[2:]); print(text); sys.exit(not ok)
