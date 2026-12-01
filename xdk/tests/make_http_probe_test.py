"""Compile the production HTTP request flow over simulated sockets."""
from pathlib import Path
import sys

root = Path(__file__).resolve().parents[2]
http = (root / 'src/http.c').read_text(encoding='utf-8')

def function(signature):
    start = http.index(signature)
    end = http.index('{', start) + 1
    depth = 1
    while depth:
        depth += (http[end] == '{') - (http[end] == '}')
        end += 1
    return http[start:end]

code = '\n'.join(map(function, (
    'static bool probe_live(', 'static bool probe_wait(', 'static bool probe_open(',
    'static int conn_write(', 'static int conn_read(', 'static const char *find_nocase(',
    'static long dechunk(', 'static bool http_get_impl(')))
fixture = (root / 'xdk/tests/http_probe_fixture.cpp').read_text(encoding='utf-8')
Path(sys.argv[1]).write_text(fixture.replace('/* ACTUAL_HTTP */', code), encoding='utf-8')
