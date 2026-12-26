import re, sys, subprocess, json, time
for l in open(sys.argv[1]):
    n, r = l.split()
    b = subprocess.run(['curl', '-sL', '-r', '0-900000', '-w', '\n%{http_code}', f'https://huggingface.co/{r}/resolve/main/tokenizer.json'], capture_output=True).stdout; t, code = b.rsplit(b'\n', 1)
    t = re.sub(r'\s*\n\s*', ' ', t.decode('utf-8', 'replace')); i = t.find('"normalizer"'); j = t.find('"vocab"')
    print('==', n, code.decode(), t[i:j][:1700] if i >= 0 else t[:80], flush=True); time.sleep(2)
