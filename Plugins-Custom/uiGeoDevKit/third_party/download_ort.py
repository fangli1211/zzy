import os
import time
import urllib.request
import urllib.error

URL = 'https://api.nuget.org/v3-flatcontainer/microsoft.ml.onnxruntime/1.32.0/microsoft.ml.onnxruntime.1.32.0.nupkg'
OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'microsoft.ml.onnxruntime.1.32.0.nupkg')
proxy = urllib.request.ProxyHandler({'http': 'http://127.0.0.1:10808',
                                     'https': 'http://127.0.0.1:10808'})
opener = urllib.request.build_opener(proxy)

for attempt in range(20):
    start = os.path.getsize(OUT) if os.path.exists(OUT) else 0
    req = urllib.request.Request(URL, headers={'User-Agent': 'Mozilla/5.0',
                                               'Range': f'bytes={start}-'})
    try:
        with opener.open(req, timeout=120) as r, open(OUT, 'ab') as f:
            total = int(r.headers.get('Content-Range', '/').split('/')[-1]) if 'Content-Range' in r.headers else start + int(r.headers.get('Content-Length', 0))
            got = 0
            while True:
                chunk = r.read(1024 * 1024)
                if not chunk:
                    break
                f.write(chunk)
                got += len(chunk)
        print(f'attempt {attempt}: start={start} got={got} total={total}')
        if os.path.getsize(OUT) >= total:
            break
    except Exception as e:
        print(f'attempt {attempt}: {type(e).__name__}: {e}')
        time.sleep(1)

print('final size', os.path.getsize(OUT))
