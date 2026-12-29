# Usage: python apply_new.py : fills the few texts added since (keyed by source text, not by position)
# from new_texts.json into every translations/relay_<code>.ts that still has them unfinished.
import re, sys, json, html
here = 'D:/relay/translations/'
data = json.load(open(here + 'work/new_texts.json', encoding='utf-8'))
def esc(t): return t.replace('&', '&amp;').replace('<', '&lt;').replace('>', '&gt;')
for code in ['es', 'pt', 'fr', 'de', 'tr', 'ar']:
    p = here + 'relay_%s.ts' % code
    raw = open(p, encoding='utf-8', newline='').read()
    tr = {s: d[code] for s, d in data.items() if code in d}
    def fix(m):
        b = m.group(0)
        s = html.unescape(re.search(r'<source>(.*?)</source>', b, re.S).group(1))
        if s not in tr or 'type="obsolete"' in b: return b
        return re.sub(r'<translation[^>]*>.*?</translation>', lambda _: '<translation>' + esc(tr[s]) + '</translation>', b, count=1, flags=re.S)
    out = re.sub(r'<message[ >].*?</message>', fix, raw, flags=re.S)
    open(p, 'w', encoding='utf-8', newline='').write(out)
    print(code, 'unfinished left', len(re.findall(r'<translation type="unfinished"', out)) )
