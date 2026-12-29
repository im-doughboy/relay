# Usage: python apply.py <code> : fills translations/relay_<code>.ts from work/<code>_*.txt
# (index|text lines, index = position in the unique list of source texts, in file order).
import re, sys, glob, html
code = sys.argv[1]
here = 'D:/relay/translations/'
p = here + 'relay_%s.ts' % code
raw = open(p, encoding='utf-8', newline='').read()
src_all = [html.unescape(x) for x in re.findall(r'<source>(.*?)</source>', raw, re.S)]
uniq = list(dict.fromkeys(src_all))
tr = {}
for f in sorted(glob.glob(here + 'work/%s_*.txt' % code)):
    for line in open(f, encoding='utf-8'):
        line = line.rstrip('\n')
        if not line: continue
        i, t = line.split('|', 1)
        tr[uniq[int(i)]] = t.replace('\\n', '\n')
def esc(t): return t.replace('&', '&amp;').replace('<', '&lt;').replace('>', '&gt;')
def fix(m):
    block = m.group(0)
    s = html.unescape(re.search(r'<source>(.*?)</source>', block, re.S).group(1))
    if s not in tr: return block
    t = esc(tr[s])
    if 'numerus="yes"' in block:
        n = block.count('<numerusform>') + block.count('<numerusform/>')
        parts = [esc(x) for x in tr[s].split('||')]
        parts += [parts[-1]] * (n - len(parts))
        forms = ''.join('<numerusform>%s</numerusform>' % x for x in parts[:n])
        return re.sub(r'<translation[^>]*>.*?</translation>', lambda _: '<translation>' + forms + '</translation>', block, flags=re.S)
    return re.sub(r'<translation[^>]*>.*?</translation>', lambda _: '<translation>' + t + '</translation>', block, count=1, flags=re.S)
out = re.sub(r'<message[ >].*?</message>', fix, raw, flags=re.S)
open(p, 'w', encoding='utf-8', newline='').write(out)
print(code, 'translated', len(tr), 'of', len(uniq), '; unfinished left', out.count('type="unfinished"'))
