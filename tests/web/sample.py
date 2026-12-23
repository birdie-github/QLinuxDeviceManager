"""Build the offline review sample with Python 3 and the standard library."""
import json
from pathlib import Path

here = Path(__file__).resolve().parent
assets = here.parents[1] / 'resources/embedded/web'


def read(name):
    return (assets / name).read_text(encoding='utf-8')


snapshot = json.loads((here / 'snapshot.json').read_text(encoding='utf-8'))
# A literal closing script tag terminates even a JSON data block.
payload = json.dumps(snapshot, ensure_ascii=False, separators=(',', ':')).replace('<', r'\u003c')
html = read('index.html').replace('/* STYLE */', read('style.css'))
html = html.replace('/* SCRIPT */', read('browser.js')).replace('>DATA<', '>' + payload + '<')
(here / 'sample.html').write_bytes(html.encode('utf-8'))
