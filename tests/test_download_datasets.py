"""Verify resumable byte ranges and gzip integrity without network access."""
import gzip
import importlib.util
import io
import tempfile
from pathlib import Path

spec = importlib.util.spec_from_file_location('downloader', Path(__file__).resolve().parents[1] / 'scripts/download_datasets.py')
downloader = importlib.util.module_from_spec(spec)
spec.loader.exec_module(downloader)


class Response(io.BytesIO):
    def __init__(self, payload, start, end):
        super().__init__(payload[start:end + 1])
        self.status = 206
        self.headers = {'Content-Range': f'bytes {start}-{end}/{len(payload)}'}


def main():
    payload = gzip.compress(b'# SNAP test\n100 200\n200 300\n')
    calls = []
    fail = True

    def urlopen(request, timeout):
        nonlocal fail
        start, end = map(int, request.get_header('Range')[len('bytes='):].split('-'))
        calls.append((start, end))
        if fail and start != 0:
            raise OSError('Simulated interrupted download')
        return Response(payload, start, end)

    downloader.urllib.request.urlopen = urlopen
    downloader.time.sleep = lambda _: None
    info = {'url': 'https://example.invalid/social.txt.gz', 'name': 'Test'}
    with tempfile.TemporaryDirectory() as temporary:
        root = Path(temporary)
        partial = root / 'social.txt.gz.part'
        partial.write_bytes(payload[:7])
        try:
            downloader.download(info, root, workers=2)
        except OSError:
            pass
        else:
            raise AssertionError('An interrupted download should fail')
        assert (root / 'social.txt.gz.part.json').exists()
        assert not (root / 'social.txt.gz').exists()
        calls.clear()
        fail = False
        downloader.download(info, root, workers=2)
        assert (root / 'social.txt.gz').read_bytes() == payload
        assert (7, len(payload) - 1) in calls
        assert not partial.exists()
        assert not (root / 'social.txt.gz.part.json').exists()
        calls.clear()
        downloader.download(info, root)
        assert not calls
    print('Passed download resume and gzip integrity checks.')


if __name__ == '__main__':
    main()
