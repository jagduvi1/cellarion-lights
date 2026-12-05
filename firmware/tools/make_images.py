# SPDX-License-Identifier: AGPL-3.0-or-later
"""Make the release files and the installer site from a PlatformIO build.

    python firmware/tools/make_images.py [env]        (env: esp32dev, the default)
    python firmware/tools/make_images.py --version    print the firmware version

Run it after `pio run -e <env>`, from anywhere. CI runs the same script, so a
release and a build at home give the same bytes. It writes, under dist/ at
the top of the repository:

    cellarion-lights-<version>-<chip>-app.bin    the app alone: for the update
                                                 form on the device's page
    cellarion-lights-<version>-<chip>-full.bin   bootloader, partition table,
                                                 boot selector and app in one
                                                 image from address 0, for
                                                 esptool. It ERASES the
                                                 settings (Wi-Fi, password,
                                                 token): the gap between the
                                                 partition table and the app,
                                                 where they live, is 0xFF.
    SHA256SUMS
    site/                                        the browser installer:
                                                 installer/index.html, a
                                                 manifest, the four parts at
                                                 their own addresses, and
                                                 ESP Web Tools (esp-web-tools/)

ESP Web Tools, the part of the page that talks to the board, is served from
the site itself, so the installer page loads no script from anywhere else.
It comes from npm's tarball of one version, checked against the hash npm
publishes for it (EWT_SHA512) before anything is taken out of it. It is
downloaded into .tools/ once (or give a tarball with EWT_TARBALL=path).

The installer writes the four parts separately on purpose: a single image
from address 0 would also overwrite the settings area, so updating from the
browser would wipe the Wi-Fi, the page password and the token (which
Cellarion shows only once). Separately written, an update keeps them; a new
install can still erase the whole chip first (the installer asks).

Only the Python standard library is needed. boot_app0.bin comes from the
Arduino core in PlatformIO's packages (PLATFORMIO_CORE_DIR, else ~/.platformio).
"""
import base64
import hashlib
import io
import json
import os
import re
import shutil
import sys
import tarfile
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
FIRMWARE = os.path.dirname(HERE)
ROOT = os.path.dirname(FIRMWARE)

# ESP Web Tools: one version, and the "integrity" npm gives for its tarball
# (npm view esp-web-tools@<version> dist.integrity). Apache-2.0.
EWT_VERSION = '10.4.0'
EWT_URL = f'https://registry.npmjs.org/esp-web-tools/-/esp-web-tools-{EWT_VERSION}.tgz'
EWT_SHA512 = '3pwkeFFm5Fj7UQo8SJNYK5RXrtNCpq6X9QoI6bMT4GBZWgrJqjn0YvM9ihG74BtMoSFYXfmDtkehuxe50PTMPQ=='
# The files the page needs: the browser build (dist/web, ES modules that load
# each other by relative names) and the licence.
EWT_FILE = re.compile(r'^package/dist/web/[A-Za-z0-9_.-]+\.js$')

# env -> (chip name in file names, ESP Web Tools chipFamily, bootloader address)
CHIPS = {
    'esp32dev': ('esp32', 'ESP32', 0x1000),
    'esp32c3': ('esp32c3', 'ESP32-C3', 0x0),
    'esp32s3': ('esp32s3', 'ESP32-S3', 0x0),
}
PARTITIONS_AT = 0x8000
BOOT_APP0_AT = 0xE000
APP_AT = 0x10000


def version():
    text = open(os.path.join(FIRMWARE, 'src', 'version.h'), encoding='utf-8').read()
    found = re.search(r'#define FIRMWARE_VERSION "([^"]+)"', text)
    if not found:
        sys.exit('FIRMWARE_VERSION not found in src/version.h')
    return found.group(1)


def boot_app0():
    core = os.environ.get('PLATFORMIO_CORE_DIR') or os.path.join(os.path.expanduser('~'), '.platformio')
    path = os.path.join(core, 'packages', 'framework-arduinoespressif32', 'tools', 'partitions', 'boot_app0.bin')
    if not os.path.isfile(path):
        sys.exit(f'Not found: {path} (build with PlatformIO first)')
    return path


def ewt_tarball():
    """The tarball's bytes, checked against EWT_SHA512."""
    path = os.environ.get('EWT_TARBALL') or os.path.join(ROOT, '.tools', f'esp-web-tools-{EWT_VERSION}.tgz')
    if os.path.isfile(path):
        data = open(path, 'rb').read()
    else:
        print(f'Downloading {EWT_URL}')
        with urllib.request.urlopen(EWT_URL, timeout=60) as answer:
            data = answer.read()
    digest = base64.b64encode(hashlib.sha512(data).digest()).decode()
    if digest != EWT_SHA512:
        sys.exit(f'esp-web-tools {EWT_VERSION}: the tarball is not the one npm published (sha512 {digest})')
    if not os.path.isfile(path):
        os.makedirs(os.path.dirname(path), exist_ok=True)
        open(path, 'wb').write(data)
    return data


def bundle_ewt(site):
    """ESP Web Tools into site/esp-web-tools/: its browser build and licence."""
    out = os.path.join(site, 'esp-web-tools')
    shutil.rmtree(out, ignore_errors=True)
    os.makedirs(out)
    count = 0
    with tarfile.open(fileobj=io.BytesIO(ewt_tarball()), mode='r:gz') as tar:
        for member in tar.getmembers():
            wanted = EWT_FILE.match(member.name) or member.name == 'package/LICENSE'
            if not wanted or not member.isfile():
                continue
            # Only the base name is used: nothing can be written outside `out`.
            name = os.path.basename(member.name)
            open(os.path.join(out, name), 'wb').write(tar.extractfile(member).read())
            count += 1
    if not os.path.isfile(os.path.join(out, 'install-button.js')):
        sys.exit('esp-web-tools: dist/web/install-button.js is not in the tarball')
    return count


def merge(parts):
    """[(address, bytes)] -> one image from address 0, gaps filled with 0xFF."""
    end = max(address + len(data) for address, data in parts)
    image = bytearray(b'\xff' * end)
    for address, data in sorted(parts):
        image[address:address + len(data)] = data
    return bytes(image)


def main():
    if sys.argv[1:] == ['--version']:
        print(version())
        return
    env = sys.argv[1] if len(sys.argv) > 1 else 'esp32dev'
    if env not in CHIPS:
        sys.exit(f'Unknown env {env}; one of {", ".join(CHIPS)}')
    chip, family, bootloader_at = CHIPS[env]
    build = os.path.join(FIRMWARE, '.pio', 'build', env)
    files = {
        'bootloader.bin': os.path.join(build, 'bootloader.bin'),
        'partitions.bin': os.path.join(build, 'partitions.bin'),
        'boot_app0.bin': boot_app0(),
        'app.bin': os.path.join(build, 'firmware.bin'),
    }
    for path in files.values():
        if not os.path.isfile(path):
            sys.exit(f'Not found: {path} (run: pio run -e {env})')
    data = {name: open(path, 'rb').read() for name, path in files.items()}
    addresses = {'bootloader.bin': bootloader_at, 'partitions.bin': PARTITIONS_AT,
                 'boot_app0.bin': BOOT_APP0_AT, 'app.bin': APP_AT}
    if data['app.bin'][:1] != b'\xe9':
        sys.exit('firmware.bin is not an ESP32 app image')

    ver = version()
    dist = os.path.join(ROOT, 'dist')
    site = os.path.join(dist, 'site')
    parts_dir = os.path.join(site, 'firmware', chip)
    os.makedirs(parts_dir, exist_ok=True)

    app_name = f'cellarion-lights-{ver}-{chip}-app.bin'
    full_name = f'cellarion-lights-{ver}-{chip}-full.bin'
    full = merge([(addresses[name], data[name]) for name in data])
    open(os.path.join(dist, app_name), 'wb').write(data['app.bin'])
    open(os.path.join(dist, full_name), 'wb').write(full)
    for name in data:
        open(os.path.join(parts_dir, name), 'wb').write(data[name])
    shutil.copyfile(os.path.join(dist, full_name), os.path.join(site, 'firmware', full_name))
    shutil.copyfile(os.path.join(dist, app_name), os.path.join(site, 'firmware', app_name))

    manifest_path = os.path.join(site, 'manifest.json')
    manifest = {
        'name': 'Cellarion lights',
        'version': ver,
        'new_install_prompt_erase': True,
        'new_install_improv_wait_time': 15,
        'builds': [],
    }
    if os.path.isfile(manifest_path):
        manifest['builds'] = [b for b in json.load(open(manifest_path, encoding='utf-8'))['builds']
                              if b['chipFamily'] != family]
    manifest['builds'].append({
        'chipFamily': family,
        'parts': [{'path': f'firmware/{chip}/{name}', 'offset': addresses[name]}
                  for name in ('bootloader.bin', 'partitions.bin', 'boot_app0.bin', 'app.bin')],
    })
    json.dump(manifest, open(manifest_path, 'w', encoding='utf-8'), indent=2)
    shutil.copyfile(os.path.join(ROOT, 'installer', 'index.html'), os.path.join(site, 'index.html'))
    ewt_files = bundle_ewt(site)

    sums = []
    for name in sorted(os.listdir(dist)):
        path = os.path.join(dist, name)
        if os.path.isfile(path) and name.endswith('.bin'):
            sums.append(f'{hashlib.sha256(open(path, "rb").read()).hexdigest()}  {name}')
    open(os.path.join(dist, 'SHA256SUMS'), 'w', encoding='utf-8').write('\n'.join(sums) + '\n')

    print(f'{full_name}: {len(full)} bytes')
    print(f'{app_name}: {len(data["app.bin"])} bytes')
    print(f'site: {os.path.relpath(site, ROOT)} ({family}; esp-web-tools {EWT_VERSION}, {ewt_files} files)')


if __name__ == '__main__':
    main()
