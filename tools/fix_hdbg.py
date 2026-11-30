import io
import re

p = 'http_relay.c'
s = io.open(p, encoding='utf-8', newline='').read()

# Merge broken HDBG string literals: a literal newline inside "..." of an
# HDBG call becomes the two-character escape \\n
pattern = re.compile(r'(HDBG\("(?:[^"\\]|\\.)*)(\n)([^"]*")')

count = 0
while True:
    m = pattern.search(s)
    if not m:
        break
    s = s[:m.start(2)] + '\\n' + s[m.end(2):]
    count += 1

io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('merged', count, 'broken literals')
bad = re.findall(r'HDBG\("[^"]*\n[^"]*"\)', s)
print('remaining broken:', len(bad))
