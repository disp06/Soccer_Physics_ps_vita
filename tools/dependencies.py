"""Fetch pinned Box2D and stb sources for the Vita and desktop builds."""
from pathlib import Path
import hashlib, urllib.request, tarfile, io
root = Path(__file__).resolve().parents[1] / 'third'
def fetch(url, expected):
    with urllib.request.urlopen(url,timeout=90) as r:
        data=r.read()
    if hashlib.sha256(data).hexdigest()!=expected:
        raise ValueError('Dependency checksum mismatch for '+url)
    return data
archive=fetch('https://codeload.github.com/erincatto/box2d/tar.gz/refs/tags/v2.4.1','d6b4650ff897ee1ead27cf77a5933ea197cbeef6705638dd181adc2e816b23c2')
with tarfile.open(fileobj=io.BytesIO(archive),mode='r:gz') as f:
    for m in f:
        name=m.name.partition('/')[2]
        if not m.isfile() or not name.startswith(('include/','src/','LICENSE')) or '..' in Path(name).parts:
            continue
        dest=root/'box2d'/name
        dest.parent.mkdir(parents=True,exist_ok=True)
        dest.write_bytes(f.extractfile(m).read())
(root/'stb').mkdir(parents=True,exist_ok=True)
for name,sha in {
 'stb_image.h':'dfc2aadda6295f67f677587773f25e5bf8c8ad427ed0db7c518525c91e72e020',
 'stb_image_write.h':'5d89edc8bffd848f3e138b2a1dbec67aadbed591894bde16ade7c83dc233af9b',
 'stb_vorbis.c':'97a8febc738e6a29fafc8d8bc557c7f17ad3db7ba6544485f59395cc6008b764'
}.items():
    (root/'stb'/name).write_bytes(fetch('https://raw.githubusercontent.com/nothings/stb/21866938dc8288aec83f31bb02e655a0d3847cd7/'+name,sha))
