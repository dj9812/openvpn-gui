import io

p = 'http_relay.c'
s = io.open(p, encoding='utf-8', newline='').read()

NL = chr(10)  # newline
CR = chr(13)  # carriage return
BS = chr(92)  # backslash

CRLF = BS + 'r' + BS + 'n'          # the four characters \r\n in source
CRLFCRLF = CRLF + CRLF

fixes = [
    # broken memchr char literal with real newline
    ("char *eol = memchr(head + i, '" + NL + "', len - i);",
     "char *eol = memchr(head + i, '" + BS + 'n' + "', len - i);"),
    # broken comment
    ("/* copy one line (" + NL + " terminated) */",
     "/* copy one line (LF terminated) */"),
    # broken Host snprintf with real CRLF inside the string literal
    ('o += (size_t)snprintf(out + o, outcap - o, "Host: %s' + CR + NL + '", host_value);',
     'o += (size_t)snprintf(out + o, outcap - o, "Host: %s' + CRLF + '", host_value);'),
    # broken blank-line check
    ("if (line_len == 2 && head[i - 2] == '" + CR + "') /* blank line: end of head */",
     "if (line_len == 2 && head[i - 2] == '" + BS + 'r' + "') /* blank line: end of head */"),
    # broken XFF snprintf with real CRLFCRLF
    ('int xl = snprintf(out + o - 2, outcap - (o - 2), "X-Forwarded-For: %s'
     + CR + NL + CR + NL + '",',
     'int xl = snprintf(out + o - 2, outcap - (o - 2), "X-Forwarded-For: %s' + CRLFCRLF + '",'),
    # broken partial-line comment (second occurrence pattern)
    ("break; /* partial line: belongs to the body, stop at headers */",
     "break; /* partial line: belongs to the body, stop at headers */"),
]

applied = 0
for old, new in fixes:
    if old in s:
        s = s.replace(old, new)
        applied += 1

io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('applied', applied, 'fixes')

# sanity: no real CR/LF should remain inside string literals of the function
i = s.find('BuildRewrittenHead')
j = s.find('per-connection worker', i)
seg = s[i:j]
for q in seg.split('"')[1::2]:  # rough: inspect quoted chunks
    if NL in q or CR in q:
        print('STILL BROKEN literal:', repr(q[:60]))
print('done')
