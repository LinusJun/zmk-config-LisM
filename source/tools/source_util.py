"""Fail closed when a pinned upstream source anchor moves."""
import re
def replace(text, old, new):
    count=text.count(old)
    if count!=1:raise ValueError(f'upstream anchor count {count}: {old[:100]}')
    return text.replace(old,new,1)
def function(text,name):
    m=re.search(r'(?m)^(?:static )?[^\n;]+\b'+name+r'\([^;]*?\)\s*\{',text)
    if not m:raise ValueError('missing function '+name)
    i=text.index('{',m.start())+1;depth=1
    while depth:
        depth+=(text[i]=='{')-(text[i]=='}');i+=1
    return text[m.start():i]
