# start.bat on Windows, as cmd reads it where a console begins with another code page: bat.py FILE [online]
# Japanese Windows begins with 932. There cmd lost its place in the first published file and ran pieces of its lines; GitHub's machines begin with 437.
# The last case: 1.1.0's own file (start-1.1.0.txt) is changed for FILE while cmd is in the middle of it, as an update to a newer version does.
# In place of the program stands one that only says how it was called. online: also downloads the published program.
import os, shutil, subprocess, sys, tempfile
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__))); from window import plain, window
sys.stdout.reconfigure(encoding='utf-8'); file = os.path.abspath(sys.argv[1]); bad = 0; net = os.environ['SystemRoot'] + r'\Microsoft.NET\Framework64\v4.0.30319\csc.exe'
WRONG = 'is not recognized', '認識されていません', 'syntax of the command', 'cannot find the', 'was unexpected'
def case(page, what, command, steps, folder, ends=True):
    global bad; bat = os.path.join(folder, 'start.bat')
    inner = {'double click': f'cmd /c ""{bat}""', 'cmd': f'cmd /c "cd /d "{folder}" & start.bat"', 'PowerShell': f'powershell -NoProfile -Command "cd \'{folder}\'; .\\start.bat"'}[command]
    end, text, ok = window(f'cmd /c "chcp {page} & {inner} & echo ENDED & ping -n 4 127.0.0.1 > nul"', [str(page), '', *steps, *([*([] if steps[-1] == 'Press any key' else ['', 'Press any key']), '', 'ENDED'] if ends else [])]); end(); ok = ok and not any(w in text for w in WRONG); bad += not ok; print(f'{"ok" if ok else "FAILED":6} {page}, {what}, {command}' + ('' if ok else '\n' + '\n'.join('       | ' + l for l in text.splitlines() if l)), flush=True)
with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as d:
    code = os.path.join(d, 'x.cs'); stub = os.path.join(d, 'x.exe'); open(code, 'w').write('class X { static void Main(string[] a) { System.Console.WriteLine("RAN " + string.Join(" ", a)); string f = System.AppDomain.CurrentDomain.BaseDirectory; if (System.IO.File.Exists(f + "next")) { System.IO.File.Delete(f + "start.bat"); System.IO.File.Move(f + "next", f + "start.bat"); } } }'); subprocess.run([net, '/nologo', '/out:' + stub, code], check=True)
    root = os.path.join(os.path.expanduser('~'), 'Downloads', 'bat test'); os.makedirs(root); zipped = tempfile.mkdtemp(dir=os.path.join(os.environ['LOCALAPPDATA'], 'Temp'))  # where Explorer opens what lies in a ZIP file
    def folder(name, program):
        f = os.path.join(root if name != 'zip' else zipped, name); shutil.rmtree(f, ignore_errors=True); os.makedirs(f); shutil.copy(file, os.path.join(f, 'start.bat'))
        if program: shutil.copy(stub, os.path.join(f, 'modelkaizo.exe'))
        return f
    try:
        for page in (932, 437, 65001):
            for command in ('double click', 'cmd', 'PowerShell') if page == 932 else ('double click',):
                for name in ('modelkaizo', '新しい フォルダー'): case(page, f'with the program in {name}', command, ['RAN start'], folder(name, True))
            os.environ['HTTPS_PROXY'] = 'http://127.0.0.1:9'
            case(page, f'without the program, N', 'double click', ['modelkaizo.exeがこのフォルダにありません', '', 'はい=Yいいえ=N', 'n', 'ENDED'], folder('no', False), ends=False)
            case(page, f'without the program, Y, no network', 'double click', ['はい=Yいいえ=N', 'y', 'ダウンロードできませんでした'], folder('no', False)); del os.environ['HTTPS_PROXY']
            if sys.argv[2:]: case(page, f'without the program, Y', 'double click', ['はい=Yいいえ=N', 'y', 'どのモデルを使いますか'], (f := folder('no', False)), ends=False); marked = os.path.exists(os.path.join(f, 'modelkaizo.exe:Zone.Identifier')); bad += not marked; print('ok    ' if marked else 'FAILED', 'what was downloaded has the mark of the internet')
            f = folder('changed', True); shutil.copy(file, os.path.join(f, 'next')); shutil.copy(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'start-1.1.0.txt'), os.path.join(f, 'start.bat'))
            if page != 932: case(page, 'the file of 1.1.0, changed while it runs', 'double click', ['RAN start', '', 'Press any key'], f)
            case(page, f'inside a ZIP file', 'double click', ['ZIPファイルの中から開いています'], folder('zip', False))
    finally: shutil.rmtree(root, ignore_errors=True); shutil.rmtree(zipped, ignore_errors=True)
sys.exit(bad != 0)
