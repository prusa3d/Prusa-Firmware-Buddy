"""
A minimal stand-in for Prusa Connect, speaking its websocket protocol.

It accepts the printer's websocket, sends it commands and serves inline file
downloads at a limited rate, so a test can watch the printer while a file is
still being downloaded.
"""
import asyncio
import json
import logging

from aiohttp import web, WSMsgType

logger = logging.getLogger(__name__)

# The address of the host as seen from the simulator (QEMU user networking).
HOST_FROM_SIMULATOR = '10.0.2.2'

TOKEN = 'fake-connect-token'

# Some (base64-encoded) hash of the file; the printer only echoes it back.
FILE_HASH = 'AAECAwQFBgcICQoLDA0ODw=='

TEAM_ID = 1

# The printer asks for chunks of this size (per message).
CHUNK_SIZE = 4096


class FakeConnect:

    def __init__(self, port: int):
        self.port = port
        self.connected = asyncio.Event()
        self.messages = []
        self.file = b''
        self.rate_bytes_per_s = 0
        # The end of the data sent so far. This assumes the printer downloads
        # the file from its start to its end, as it does for binary gcode
        # (plain gcode is downloaded starting with its tail).
        self.bytes_sent = 0
        self._ws = None
        self._runner = None
        self._serving = asyncio.Lock()
        self._tasks = set()

    async def start(self):
        app = web.Application()
        app.router.add_get('/p/ws', self._handle_ws)
        self._runner = web.AppRunner(app)
        await self._runner.setup()
        await web.TCPSite(self._runner, '127.0.0.1', self.port).start()

    async def stop(self):
        tasks = list(self._tasks)
        for task in tasks:
            task.cancel()
        await asyncio.gather(*tasks, return_exceptions=True)
        if self._ws is not None:
            await self._ws.close()
        await self._runner.cleanup()

    async def start_download(self, *, command_id: int, path: str, file: bytes,
                             rate_bytes_per_s: int):
        """Tell the printer to download the file to the path."""
        self.file = file
        self.rate_bytes_per_s = rate_bytes_per_s
        self.bytes_sent = 0
        await self._send_command(command_id,
                                 'START_INLINE_DOWNLOAD',
                                 path=path,
                                 orig_size=len(file),
                                 team_id=TEAM_ID,
                                 hash=FILE_HASH)

    @property
    def download_done(self) -> bool:
        return len(self.file) > 0 and self.bytes_sent == len(self.file)

    async def _send_command(self, command_id: int, command: str, **kwargs):
        message = {'command': command, 'kwargs': kwargs}
        logger.info('Sending command %X: %s', command_id, message)
        await self._ws.send_str(f'J{command_id:08X}' + json.dumps(message))

    async def _handle_ws(self, request):
        ws = web.WebSocketResponse(protocols=('prusa-connect', ))
        await ws.prepare(request)
        logger.info('Printer connected')
        self._ws = ws
        self.connected.set()

        async for msg in ws:
            if msg.type != WSMsgType.TEXT:
                continue
            message = json.loads(msg.data)
            if message.get('transfer') == 'inline':
                task = asyncio.create_task(self._serve_segment(message))
                self._tasks.add(task)
                task.add_done_callback(self._tasks.discard)
            else:
                logger.debug('Printer sent: %s', message)
                self.messages.append(message)

        logger.info('Printer disconnected')
        return ws

    async def _serve_segment(self, request: dict):
        file_id = request['file_id']
        start = request['start']
        end = request['end']  # inclusive
        logger.info('Serving file %X bytes %d-%d', file_id, start, end)
        ws = self._ws
        async with self._serving:
            for offset in range(start, end + 1, CHUNK_SIZE):
                chunk = self.file[offset:min(offset + CHUNK_SIZE, end + 1)]
                try:
                    await ws.send_bytes(f'T{file_id:08X}'.encode() + chunk)
                except ConnectionResetError:
                    logger.info('Printer gone, stopped serving file %X',
                                file_id)
                    return
                self.bytes_sent = max(self.bytes_sent, offset + len(chunk))
                await asyncio.sleep(len(chunk) / self.rate_bytes_per_s)
