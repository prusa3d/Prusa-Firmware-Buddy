"""
Files downloaded from Prusa Connect while the printer is not printing.
"""
import asyncio
import logging
import struct
from pathlib import Path

import aiohttp
import pytest

from .actions import encoder, screen, utils
from .fake_connect import FakeConnect, HOST_FROM_SIMULATOR, TOKEN
from .test_prusa_link import (PRUSALINK_EEPROM, gcode_file, stop_print,
                              valid_headers, wait_for_printer_state,
                              wui_base_url)
from simulator import Printer

logger = logging.getLogger(__name__)

pytestmark = [pytest.mark.asyncio]

# A binary gcode of about 900 kB, with its first gcode block at about 10 %.
BGCODE = 'test_binary_heatshrink.bgcode'

# The printer asks Connect for the file in segments of this size.
SEGMENT_SIZE = 256 * 1024


@pytest.fixture
def fake_connect_port(unused_tcp_port_factory):
    return unused_tcp_port_factory()


@pytest.fixture
def specific_eeprom_variables(fake_connect_port):
    return {
        **PRUSALINK_EEPROM,
        'Connect Host':
        struct.pack('<21s', HOST_FROM_SIMULATOR.encode()),
        'Connect Token':
        struct.pack('<21s', TOKEN.encode()),
        'Connect Port':
        struct.pack('<H', fake_connect_port),
        'Connect TLS':
        struct.pack('<B', False),
        'Connect Enabled':
        struct.pack('<B', True),
    }


@pytest.fixture
async def fake_connect(fake_connect_port):
    connect = FakeConnect(fake_connect_port)
    await connect.start()
    yield connect
    await connect.stop()


@pytest.fixture
def bgcode():
    tests_dir = Path(__file__).parents[1]
    return (tests_dir / 'unit' / 'common' / 'gcode' / 'reader' /
            BGCODE).read_bytes()


@pytest.fixture
async def printer_on_connect(printer_factory, printer_flash_dir, data_dir,
                             fake_connect):
    # Sliced with input shaper, so that the printer starts it without asking.
    gcode = (data_dir / gcode_file).read_bytes()
    check = b'M862.1 P0.4 ; nozzle diameter check\n'
    assert gcode.count(check) == 1
    gcode = gcode.replace(check, check + b'M862.6 P"Input Shaper"\n')
    (printer_flash_dir / gcode_file).write_bytes(gcode)

    async with printer_factory() as printer:
        printer: Printer
        await utils.wait_for_bootstrap(printer)
        await asyncio.wait_for(fake_connect.connected.wait(), timeout=120)

        async with aiohttp.ClientSession(
                base_url=wui_base_url(printer)) as client:
            yield printer, client


async def test_download_keeps_stopped_print_result(printer_on_connect,
                                                   fake_connect, bgcode):
    """
    A file downloaded from Connect (e.g. added to the queue) while the printer
    shows the result of the last print must not open its preview: the user
    has to clear the bed and set the printer ready first, and the preview
    would lock the screen until the file is downloaded enough.
    """
    _, client = printer_on_connect
    async with client.post('/api/v1/files/usb/BOX~1.GCO',
                           headers=valid_headers()) as start:
        assert start.status == 204
    await wait_for_printer_state(client, 'PRINTING', timeout_s=60)

    await stop_print(client, timeout_s=120)
    await wait_for_printer_state(client, 'STOPPED', timeout_s=120)

    await fake_connect.start_download(command_id=0x100,
                                      path='/usb/queued.bgcode',
                                      file=bgcode,
                                      rate_bytes_per_s=32 * 1024)

    # Opening the preview would end the stopped print and report IDLE. The
    # printer opens it when the download starts; data past the first segment
    # means the download is well underway. Stop before the download finishes,
    # the simulator's emulated USB drive crashes when the file is completed.
    loop = asyncio.get_running_loop()
    deadline = loop.time() + 60
    while fake_connect.bytes_sent <= SEGMENT_SIZE:
        assert loop.time() < deadline, 'The download did not progress'
        async with client.get('/api/v1/status',
                              headers=valid_headers()) as status_r:
            assert status_r.status == 200
            state = (await status_r.json())['printer']['state']
        assert state == 'STOPPED', f'{fake_connect.bytes_sent} B downloaded'
        await asyncio.sleep(0.5)


async def test_download_preview_waits_only_for_file_start(
        printer_on_connect, fake_connect, bgcode):
    """
    A file downloaded from Connect to an idle printer opens its preview. The
    preview shows "Downloading" only until the start of the file (metadata,
    thumbnails and the first gcode) is there, not for the whole download.
    """
    printer, _ = printer_on_connect
    await fake_connect.start_download(command_id=0x100,
                                      path='/usb/idle.bgcode',
                                      file=bgcode,
                                      rate_bytes_per_s=len(bgcode) // 90)

    seen_downloading = False
    # Two reads in a row, so that a single misread does not count.
    reads_without_downloading = 0
    loop = asyncio.get_running_loop()
    deadline = loop.time() + 180
    while not fake_connect.download_done:
        assert loop.time() < deadline, 'The download did not progress'
        text = (await screen.read(printer)).lower()
        sent_percent = 100 * fake_connect.bytes_sent // len(bgcode)
        logger.info('%d %% downloaded, screen: %s', sent_percent, text)
        if 'downloading' in text:
            seen_downloading = True
            reads_without_downloading = 0
        elif seen_downloading:
            reads_without_downloading += 1
            if reads_without_downloading == 2:
                logger.info('Downloading left the screen at %d %%',
                            sent_percent)
                # The preview shows the file name.
                assert 'idle' in text, 'Downloading left for something else'
                assert sent_percent < 50
                return

    pytest.fail('Downloading did not leave the screen until the whole file '
                f'was downloaded (seen downloading: {seen_downloading})')


async def test_download_wait_back_returns_home(printer_on_connect,
                                               fake_connect, bgcode):
    """
    The "Downloading" screen of the preview can be left with its Back button,
    so that the user can use the printer meanwhile. The download continues
    and the preview does not come back.
    """
    printer, client = printer_on_connect
    await fake_connect.start_download(command_id=0x100,
                                      path='/usb/back.bgcode',
                                      file=bgcode,
                                      rate_bytes_per_s=len(bgcode) // 180)
    await asyncio.wait_for(screen.wait_for_text(printer, 'downloading'),
                           timeout=60)

    # Back is the only button.
    await encoder.click(printer)

    loop = asyncio.get_running_loop()
    deadline = loop.time() + 20
    while not await screen.is_on_homescreen(printer):
        assert loop.time() < deadline, 'Back did not leave the preview'
    sent_at_back = fake_connect.bytes_sent

    # The printer asks for the file in segments, so data past the first one
    # means it keeps downloading. Stop before the download finishes, the
    # simulator's emulated USB drive crashes when the file is completed.
    deadline = loop.time() + 120
    # Two reads in a row, so that a single misread does not count.
    reads_off_homescreen = 0
    while fake_connect.bytes_sent <= SEGMENT_SIZE:
        assert loop.time() < deadline, 'The download did not continue'
        text = (await screen.read(printer)).lower()
        assert 'downloading' not in text, 'The preview came back'
        if all(fragment in text for fragment in ('preheat', 'settings')):
            reads_off_homescreen = 0
        else:
            reads_off_homescreen += 1
            assert reads_off_homescreen < 2, 'The printer left the home screen'
    assert not fake_connect.download_done
    assert sent_at_back < SEGMENT_SIZE, 'Back pressed too late to tell'

    async with client.get('/api/v1/status',
                          headers=valid_headers()) as status_r:
        assert status_r.status == 200
        assert (await status_r.json())['printer']['state'] == 'IDLE'
