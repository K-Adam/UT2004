"""The file set and the ini overrides that the Android, iOS and web packers share.

Run with the path of a Default.ini, it applies the phone defaults to it, which the iOS build does.
"""
import os
import sys

# Phone defaults: the two costliest effects and the denser plants off, VSync instead of the per-frame GPU wait.
PHONE_INI = [
    (b'%s=%s' % (k, old), b'%s=%s' % (k, new)) for k, old, new in (
        (b'ReduceMouseLag', b'True', b'False'),
        (b'UseVSync', b'False', b'True'),
        (b'VolumetricFog', b'True', b'False'),
        (b'GlobalIllumination', b'True', b'False'),
        (b'ImprovedFoliage', b'True', b'False'),
        (b'ResolutionScale', b'100', b'75'))]


def walk(src, dest, exts=None):
    for root, dirs, files in os.walk(src):
        for f in files:
            ext = os.path.splitext(f)[1].lower()
            if exts and ext not in exts:
                continue
            path = os.path.join(root, f)
            yield path, dest + '/' + os.path.relpath(path, src).replace(os.sep, '/')


def collect(source, scripts, prefix=''):
    """Lists (path, packed name) pairs. The scripts stay outside prefix, where Default.ini looks for them."""
    files = list(walk(os.path.join(source, 'System'), prefix + 'System'))
    files += walk(scripts, 'Scripts', {'.u', '.ucl'})
    files += walk(os.path.join(source, 'KarmaData'), prefix + 'KarmaData')
    files += walk(os.path.join(source, 'Foliage'), prefix + 'Foliage')
    files += walk(os.path.join(source, 'HDTextures'), prefix + 'HDTextures')
    for f in ('UT2004Logo.png', 'Unreal.bmp'):
        files.append((os.path.join(source, 'Help', f), prefix + 'Help/' + f))
    return files


def read(src, rel, overrides):
    with open(src, 'rb') as f:
        data = f.read()
    for old, new in overrides.get(rel, []):
        assert old in data, (rel, old)
        data = data.replace(old, new)
    return data


if __name__ == '__main__':
    ini = sys.argv[1]
    data = read(ini, ini, {ini: PHONE_INI})
    with open(ini, 'wb') as f:
        f.write(data)
