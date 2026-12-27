# start.bat on Windows, as cmd reads it where a console begins with another code page: bat.py FILE [online]
# Japanese Windows begins with 932. There cmd lost its place in the first published file and ran pieces of its lines; GitHub's machines begin with 437.
# In place of the program stands one that only says how it was called. online: also downloads the published program.
import os, shutil, subprocess, sys, tempfile, winreg
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__))); from window import plain, window
sys.stdout.reconfigure(encoding='utf-8'); file = os.path.abspath(sys.argv[1]); bad = 0; net = os.environ['SystemRoot'] + r'\Microsoft.NET\Framework64\v4.0.30319\csc.exe'
WRONG = 'is not recognized', '認識されていません', 'syntax of the command', 'cannot find the', 'was unexpected'
def usual(page):  # the code page that a new console of this person begins with; None: that of the system
    with winreg.CreateKey(winreg.HKEY_CURRENT_USER, 'Console') as k:
        if page: winreg.SetValueEx(k, 'CodePage', 0, winreg.REG_DWORD, page)
        else: winreg.DeleteValue(k, 'CodePage')
def case(what, command, steps, folder):
    global bad; bat = os.path.join(folder, 'start.bat')
    inner = {'double click': f'cmd /c ""{bat}""', 'cmd': f'cmd /c "cd /d "{folder}" & start.bat"', 'PowerShell': f'powershell -NoProfile -Command "cd \'{folder}\'; .\\start.bat"'}[command]
    end, text, ok = window(f'cmd /c "chcp & {inner} & ping -n 4 127.0.0.1 > nul"', steps); end(); ok = ok and not any(w in text for w in WRONG); bad += not ok; print(f'{"ok" if ok else "FAILED":6} {what}, {command}' + ('' if ok else '\n' + '\n'.join('       | ' + l for l in text.splitlines() if l)), flush=True)
with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as d:
    code = os.path.join(d, 'x.cs'); stub = os.path.join(d, 'x.exe'); open(code, 'w').write('class X { static void Main(string[] a) { System.Console.WriteLine("RAN " + string.Join(" ", a)); } }'); subprocess.run([net, '/nologo', '/out:' + stub, code], check=True)
    root = os.path.join(os.path.expanduser('~'), 'Downloads', 'bat test'); os.makedirs(root)
    def folder(name, program):
        f = os.path.join(root if name != 'zip' else d, name); shutil.rmtree(f, ignore_errors=True); os.makedirs(f); shutil.copy(file, os.path.join(f, 'start.bat'))
        if program: shutil.copy(stub, os.path.join(f, 'modelkaizo.exe'))
        return f
    try:
        for page in (932, 437, 65001):
            usual(page)
            for command in ('double click', 'cmd', 'PowerShell'):
                for name in ('modelkaizo', '新しい フォルダー'): case(f'{page}, with the program in {name}', command, [str(page), '', 'RAN start'], folder(name, True))
            os.environ['HTTPS_PROXY'] = 'http://127.0.0.1:9'
            case(f'{page}, without the program, N', 'double click', ['modelkaizo.exeがこのフォルダにありません', '', 'はい=Yいいえ=N', 'n'], folder('no', False))
            case(f'{page}, without the program, Y, no network', 'double click', ['はい=Yいいえ=N', 'y', 'ダウンロードできませんでした'], folder('no', False)); del os.environ['HTTPS_PROXY']
            if sys.argv[2:]: case(f'{page}, without the program, Y', 'double click', ['はい=Yいいえ=N', 'y', 'どのモデルを使いますか'], folder('no', False))
            case(f'{page}, inside a ZIP file', 'double click', ['ZIPファイルの中から開いています'], folder('zip', False))
    finally: usual(None); shutil.rmtree(root, ignore_errors=True)
sys.exit(bad != 0)
