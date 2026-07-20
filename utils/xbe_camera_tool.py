#!/usr/bin/env python3
"""Bench tool for the Buddy3D camera support on the xBuddy extension board.

Talks Modbus RTU over the RS485 bus to:

- the extension board itself (USB port power),
- the extension's USB device registry,
- the camera, which the extension answers from its register cache or
  forwards to the camera over USB.

A camera write is confirmed as soon as the extension accepts it; the result
reported by the camera is read with long-write-status. While the extension
refreshes its cache it answers uncached requests with SlaveDeviceBusy; such
requests are repeated automatically.

Examples:
    python utils/xbe_camera_tool.py --port COM9 toggle on
    python utils/xbe_camera_tool.py --port COM9 cam-status
    python utils/xbe_camera_tool.py --port /dev/ttyUSB0 wifi-ssid-set MyWifi
"""

from __future__ import annotations

import argparse
import time
from functools import partial

import serial

EXTENSION_SLAVE = 0x21
CAMERA_SLAVE = 0x24
USB_REGISTRY_SLAVE = 0x25

FC_READ_HOLDING_REGISTERS = 0x03
FC_WRITE_MULTIPLE_REGISTERS = 0x10

EXCEPTION_ILLEGAL_ADDRESS = 2
EXCEPTION_SLAVE_DEVICE_BUSY = 6
EXCEPTION_NAMES = {
    1: "IllegalFunction",
    2: "IllegalAddress",
    3: "IllegalValue",
    4: "SlaveDeviceFailure",
    6: "SlaveDeviceBusy",
    10: "GatewayPathUnavailable",
    11: "GatewayTargetTimeout",
}

READ_SLICE_S = 0.05  # a slice without new bytes ends the response
BUSY_RETRIES = 40
BUSY_RETRY_DELAY_S = 0.05

# Extension board config register file (xbuddy_extension::modbus::Config)
CONFIG_ADDR = 0x9000
CONFIG_REGS = 13
CONFIG_USB_POWER = 8  # register index within the file
CONFIG_MMU_NRESET = 10
CONFIG_ACTIVITY = 12

# USB device registry: record N starts at REG_USB_DEVICE_BASE + N * stride
REG_USB_DEVICE_COUNT = 0xC000
REG_USB_DEVICE_BASE = 0xC100
REG_USB_DEVICE_STRIDE = 0x100
USB_DEVICE_FIELDS = 5  # cdc_idx, VID, PID, type, status
USB_MAX_DEVICES = 1

# Camera registers, see src/puppy/xbuddy_extension/camera_registers.hpp
REG_BOOT_STATUS = 0x8000
REG_FW_VERSION = 0x8010
REG_SERIAL_NUM = 0x8013
REG_TOKEN = 0x8015
REG_FINGERPRINT = 0x801F
REG_WIFI_STATUS = 0x8033
REG_IR_MODE = 0x8035
REG_SSID = 0x8036
REG_PASSWORD = 0x8046
REG_PHOTO_INTERVAL = 0x8066
REG_SD_CARD_STATUS = 0x8067
REG_TIMELAPSE_JOB_NAME = 0x8068
REG_TIMELAPSE_VIDEO_STATUS = 0x8088
REG_WEBRTC = 0x8089
REG_RTSP = 0x808A
REG_VOLUME = 0x808B
REG_SD_CARD_SPACE = 0x808C
REG_WIFI_IP = 0x8092
REG_WIFI_MAC = 0x8094
REG_TIMELAPSE_MODE = 0x8097
REG_TIMELAPSE_ENABLE = 0x8098
REG_ETH_STATUS = 0x8099
REG_ETH_IP = 0x809A
REG_ETH_MAC = 0x809C
REG_REBOOT = 0x9010
REG_UPGRADE = 0x9011
REG_WIFI_CONNECT = 0x9012
REG_TIMELAPSE_TAKE_PHOTO = 0x9013
REG_PRINTING_STATUS = 0x9015
REG_TIMELAPSE_CHANGE_Z = 0x9016
REG_TRIGGER_AI = 0x9017
REG_LONG_WRITE_STATUS = 0xA000  # answered by the extension

FW_VERSION_REGS = 3
TOKEN_REGS = 10
FINGERPRINT_REGS = 20
SSID_REGS = 16
JOB_NAME_REGS = 32

# Register values shown by name; the names follow the firmware enums
CAMERA_STATUSES = {
    0: "unknown",
    1: "booting",
    2: "ok",
    3: "offline",
    4: "timeout",
    5: "error",
}
LONG_WRITE_STATUSES = {
    0: "idle",
    1: "in_progress",
    2: "ok",
    3: "camera_error",
    4: "timeout",
    5: "path_unavailable",
    6: "protocol_error",
}
WIFI_STATUSES = {
    0: "module_missing",
    1: "missing_cfg",
    2: "missing_ssid",
    3: "missing_pwd",
    4: "cfg_ok_disconnected",
    5: "connected",
    6: "connect_failed",
}
ETH_STATUSES = {0: "disconnected", 1: "link", 2: "link_ip"}
SD_CARD_STATUSES = {
    0: "not_detected",
    1: "detected_ro",
    2: "detected_rw",
    3: "detected_full",
}
VIDEO_STATUSES = {0: "idle", 1: "in_progress", 2: "done", 3: "failed"}
DEVICE_TYPES = {0: "unknown", 1: "camera"}
USB_DEVICE_STATUSES = {**CAMERA_STATUSES, 0xFFFF: "n/a"}

# Writable values, keyed by the command line name
ON_OFF = {"off": 0, "on": 1}
ON_OFF_NAMES = {0: "off", 1: "on"}
IR_MODES = {"day": 1, "night": 2, "auto": 3, "off": 1, "on": 2}
IR_MODE_NAMES = {1: "day", 2: "night", 3: "auto"}
TIMELAPSE_MODES = {"off": 1, "time": 2, "trigger": 3, "change-z": 4}
TIMELAPSE_MODE_NAMES = {value: name for name, value in TIMELAPSE_MODES.items()}
PRINTING_STATUSES = {
    "Unknown": 0,
    "Idle": 1,
    "Printing": 2,
    "Paused": 3,
    "Finished": 4,
    "Stopped": 5,
    "Ready": 6,
    "Busy": 7,
    "Attention": 8,
    "Error": 9,
}

# ---------------------------------------------------------------------------
# Modbus RTU framing


def crc16(data: bytes) -> int:
    """Modbus RTU CRC; a frame including its own CRC yields 0."""
    crc = 0xFFFF
    for byte in data:
        crc ^= byte
        for _ in range(8):
            crc = (crc >> 1) ^ 0xA001 if crc & 1 else crc >> 1
    return crc


def regs_to_bytes(regs: list[int]) -> bytes:
    return b"".join(reg.to_bytes(2, "big") for reg in regs)


def frame(slave: int, function: int, payload: bytes) -> bytes:
    body = bytes([slave, function]) + payload
    return body + crc16(body).to_bytes(2, "little")


def read_request(slave: int, reg: int, count: int) -> bytes:
    return frame(slave, FC_READ_HOLDING_REGISTERS, regs_to_bytes([reg, count]))


def write_request(slave: int, reg: int, values: list[int]) -> bytes:
    data = regs_to_bytes(values)
    return frame(slave, FC_WRITE_MULTIPLE_REGISTERS,
                 regs_to_bytes([reg, len(values)]) + bytes([len(data)]) + data)


def exception_code(response: bytes, slave: int, function: int) -> int | None:
    """Code of a Modbus exception response, None for any other response."""
    if (len(response) == 5 and crc16(response) == 0 and response[0] == slave
            and response[1] == function | 0x80):
        return response[2]
    return None


def exception_name(code: int) -> str:
    return EXCEPTION_NAMES.get(code, str(code))


def read_response(response: bytes, slave: int, count: int) -> list[int] | None:
    """Register values of an FC03 response; prints why and returns None if invalid."""
    if not response:
        print("No response")
        return None
    code = exception_code(response, slave, FC_READ_HOLDING_REGISTERS)
    if code is not None:
        print("Modbus exception:", exception_name(code))
        return None
    header = bytes([slave, FC_READ_HOLDING_REGISTERS, 2 * count])
    if (len(response) != 5 + 2 * count or crc16(response) != 0
            or response[:3] != header):
        print("Invalid response")
        return None
    return [
        int.from_bytes(response[i:i + 2], "big")
        for i in range(3, 3 + 2 * count, 2)
    ]


def write_error(response: bytes, slave: int, reg: int,
                count: int) -> str | None:
    """Why an FC16 response does not confirm the write, None if it does."""
    if not response:
        return "no response"
    code = exception_code(response, slave, FC_WRITE_MULTIPLE_REGISTERS)
    if code is not None:
        return f"Modbus exception {exception_name(code)}"
    echo = bytes([slave, FC_WRITE_MULTIPLE_REGISTERS]) + regs_to_bytes(
        [reg, count])
    if len(response) != 8 or crc16(response) != 0 or response[:6] != echo:
        return "invalid response"
    return None


# ---------------------------------------------------------------------------
# Serial transport


def send_and_receive(ser: serial.Serial, request: bytes,
                     timeout_s: float) -> bytes:
    """Send one request and collect the response until the line goes quiet."""
    ser.reset_input_buffer()
    print("TX:", request.hex(" "))
    # perf_counter: time.monotonic() ticks in ~16 ms steps on Windows
    start = time.perf_counter()
    ser.write(request)
    ser.flush()
    response = bytearray()
    received = start
    while time.perf_counter() - start < timeout_s:
        chunk = ser.read(max(1, ser.in_waiting))
        if chunk:
            response += chunk
            received = time.perf_counter()
        elif response:
            break
    if response:
        print("RX:", response.hex(" "),
              f"({(received - start) * 1000:.0f} ms)")
    else:
        print("RX: no response")
    return bytes(response)


def exchange(args, request: bytes) -> bytes:
    """Send a request, repeating it while the slave answers SlaveDeviceBusy."""
    timeout_s = args.timeout_ms / 1000
    with serial.Serial(args.port, args.baud, timeout=READ_SLICE_S) as ser:
        response = send_and_receive(ser, request, timeout_s)
        for attempt in range(1, BUSY_RETRIES + 1):
            if exception_code(response, request[0],
                              request[1]) != EXCEPTION_SLAVE_DEVICE_BUSY:
                break
            print(f"Slave busy, retry {attempt}/{BUSY_RETRIES}")
            time.sleep(BUSY_RETRY_DELAY_S)
            response = send_and_receive(ser, request, timeout_s)
    return response


def read_regs(args, slave: int, reg: int, count: int) -> list[int] | None:
    return read_response(exchange(args, read_request(slave, reg, count)),
                         slave, count)


def write_regs(args, slave: int, reg: int, values: list[int]) -> bool:
    response = exchange(args, write_request(slave, reg, values))
    error = write_error(response, slave, reg, len(values))
    print(f"Write failed: {error}" if error else "OK")
    return error is None


# ---------------------------------------------------------------------------
# Register value formatting


def text_to_regs(text: str, min_regs: int = 1) -> list[int]:
    """Pack ASCII text two characters per register, zero-padded."""
    data = text.encode("ascii")
    size = 2 * max(min_regs, (len(data) + 1) // 2)
    data = data.ljust(size, b"\0")
    return [int.from_bytes(data[i:i + 2], "big") for i in range(0, size, 2)]


def show_text(regs: list[int]) -> str:
    return regs_to_bytes(regs).rstrip(b"\0").decode("utf-8", errors="replace")


def named(names: dict[int, str], value: int) -> str:
    return f"{value} ({names.get(value, '?')})"


def show_name(names: dict[int, str]):
    return lambda regs: named(names, regs[0])


def show_with_unit(unit: str):
    return lambda regs: f"{regs[0]} {unit}"


def show_u32(regs: list[int]) -> str:
    return str(regs[0] << 16 | regs[1])


def show_ipv4(regs: list[int]) -> str:
    return ".".join(str(byte) for byte in regs_to_bytes(regs))


def show_mac(regs: list[int]) -> str:
    return ":".join(f"{byte:02X}" for byte in regs_to_bytes(regs))


def show_fw_version(regs: list[int]) -> str:
    return ".".join(str(part) for part in regs)


def show_sd_space(regs: list[int]) -> str:
    total, free, used = (regs[i] << 16 | regs[i + 1] for i in range(0, 6, 2))
    return f"{total} MB total, {free} MB free, {used} MB used"


# ---------------------------------------------------------------------------
# Command line argument types


def int_in_range(low: int, high: int):

    def integer(text: str) -> int:
        value = int(text)
        if not low <= value <= high:
            raise argparse.ArgumentTypeError(f"must be {low}-{high}")
        return value

    return integer


def mm_in_range(low: float, high: float):
    """Millimeters, converted to the 0.01 mm register unit."""

    def millimeters(text: str) -> int:
        mm = float(text)
        if not low <= mm <= high:
            raise argparse.ArgumentTypeError(f"must be {low}-{high} mm")
        return round(mm * 100)

    return millimeters


def ascii_text(max_chars: int):

    def text(value: str) -> str:
        if not value.isascii() or len(value) > max_chars:
            raise argparse.ArgumentTypeError(
                f"must be at most {max_chars} ASCII characters")
        return value

    return text


# ---------------------------------------------------------------------------
# Commands; each returns True on success


def cmd_toggle(args) -> bool:
    on = int(args.state == "on")
    reg = CONFIG_ADDR + CONFIG_USB_POWER
    response = exchange(args, write_request(args.addr, reg, [on]))
    error = write_error(response, args.addr, reg, 1)
    if error is None:
        print("OK")
        return True
    # Current firmware only accepts the config register file as a whole.
    code = exception_code(response, args.addr, FC_WRITE_MULTIPLE_REGISTERS)
    if code != EXCEPTION_ILLEGAL_ADDRESS:
        print(f"Write failed: {error}")
        return False

    print("Single register rejected, writing the whole config register file.")
    print("WARNING: this also switches off fans, LEDs and MMU power.")
    print("Press Ctrl+C within 3 s to abort.")
    time.sleep(3)
    config = [0] * CONFIG_REGS
    config[CONFIG_USB_POWER] = on
    config[CONFIG_MMU_NRESET] = 1
    config[CONFIG_ACTIVITY] = int(time.monotonic() * 1000) & 0xFFFF
    return write_regs(args, args.addr, CONFIG_ADDR, config)


def cmd_list(args) -> bool:
    regs = read_regs(args, USB_REGISTRY_SLAVE, REG_USB_DEVICE_COUNT, 1)
    if regs is not None:
        print(f"Mounted USB devices: {regs[0]}")
    return regs is not None


def cmd_device(args) -> bool:
    base = REG_USB_DEVICE_BASE + args.index * REG_USB_DEVICE_STRIDE
    regs = read_regs(args, USB_REGISTRY_SLAVE, base, USB_DEVICE_FIELDS)
    if regs is None:
        return False
    cdc_idx, vid, pid, device_type, status = regs
    print(f"Device {args.index}: cdc_idx={cdc_idx} VID=0x{vid:04X} "
          f"PID=0x{pid:04X} type={named(DEVICE_TYPES, device_type)} "
          f"status={named(USB_DEVICE_STATUSES, status)}")
    return True


def read_camera(args, label: str, reg: int, count: int, show) -> bool:
    regs = read_regs(args, args.cam_addr, reg, count)
    if regs is not None:
        print(f"{label}: {show(regs)}")
    return regs is not None


def write_camera(args, reg: int, values: list[int]) -> bool:
    return write_regs(args, args.cam_addr, reg, values)


def write_trigger(args, reg: int) -> bool:
    return write_camera(args, reg, [1])


def write_choice(args, reg: int, values: dict[str, int]) -> bool:
    return write_camera(args, reg, [values[args.value]])


def write_text(args, reg: int, min_regs: int) -> bool:
    return write_camera(args, reg, text_to_regs(args.value, min_regs))


def write_number(args, reg: int) -> bool:
    return write_camera(args, reg, [args.value])


def write_trigger_ai(args) -> bool:
    return write_camera(args, REG_TRIGGER_AI, [args.x, args.y, args.z])


class ArgumentParser(argparse.ArgumentParser):
    """Keeps the error for an unknown command short; --help lists them all."""

    def error(self, message):
        if message.startswith("argument command: invalid choice"):
            message = message.split(" (choose from ")[0] + ", see --help"
        super().error(message)


class CommandLine:
    """Command line parser that lists the commands by topic in --help."""

    def __init__(self):
        self.parser = ArgumentParser(
            description=__doc__,
            formatter_class=argparse.RawDescriptionHelpFormatter)
        self.parser.add_argument("--port",
                                 required=True,
                                 help="serial port, e.g. COM9 or /dev/ttyUSB0")
        self.parser.add_argument("--baud",
                                 type=int,
                                 default=230400,
                                 help="baud rate (default: %(default)s)")
        self.parser.add_argument(
            "--addr",
            type=partial(int, base=0),
            default=EXTENSION_SLAVE,
            help="extension board address (default: 0x%(default)X)")
        self.parser.add_argument(
            "--cam-addr",
            type=partial(int, base=0),
            default=CAMERA_SLAVE,
            help="camera address (default: 0x%(default)X)")
        self.parser.add_argument(
            "--timeout-ms",
            type=int,
            default=1000,
            help="response timeout (default: %(default)s ms)")
        self.commands = self.parser.add_subparsers(metavar="command",
                                                   required=True,
                                                   help="see the list below")
        self.topics: list[tuple[str, list[tuple[str, str]]]] = []

    def topic(self, title: str):
        self.topics.append((title, []))

    def add(self, name: str, description: str, run, reg: int | None = None):
        if reg is not None:
            description += f" (0x{reg:04X})"
        self.topics[-1][1].append((name, description))
        command = self.commands.add_parser(name, description=description)
        command.set_defaults(run=run)
        return command

    def read(self, name, description, reg, count, show):
        run = partial(read_camera,
                      label=description,
                      reg=reg,
                      count=count,
                      show=show)
        self.add(name, description, run, reg)

    def trigger(self, name, description, reg):
        self.add(name, description, partial(write_trigger, reg=reg), reg)

    def choice(self, name, description, reg, arg, values):
        run = partial(write_choice, reg=reg, values=values)
        command = self.add(name, description, run, reg)
        command.add_argument("value",
                             metavar=arg,
                             choices=values,
                             help=", ".join(values))

    def text(self, name, description, reg, arg, max_chars, min_regs=1):
        run = partial(write_text, reg=reg, min_regs=min_regs)
        command = self.add(name, description, run, reg)
        command.add_argument("value",
                             metavar=arg,
                             type=ascii_text(max_chars),
                             help=f"up to {max_chars} characters")

    def number(self, name, description, reg, arg, arg_type):
        command = self.add(name, description, partial(write_number, reg=reg),
                           reg)
        command.add_argument("value", metavar=arg, type=arg_type)

    def build(self) -> argparse.ArgumentParser:
        lines = ["commands:"]
        for title, commands in self.topics:
            lines += ["", f"  {title}"]
            lines += [f"    {name:24}{text}" for name, text in commands]
        lines += ["", "Run a command with --help to see its arguments."]
        self.parser.epilog = "\n".join(lines)
        return self.parser


def build_parser() -> argparse.ArgumentParser:
    cli = CommandLine()

    cli.topic("Extension board")
    toggle = cli.add("toggle", "Switch USB port power", cmd_toggle)
    toggle.add_argument("state", choices=["on", "off"])
    cli.add("list", "Number of mounted USB devices", cmd_list)
    device = cli.add("device", "USB device registry record", cmd_device)
    device.add_argument("index", type=int_in_range(0, USB_MAX_DEVICES - 1))

    cli.topic("Camera")
    cli.read("cam-status", "Camera boot status", REG_BOOT_STATUS, 1,
             show_name(CAMERA_STATUSES))
    cli.read("long-write-status", "Result of the last camera write",
             REG_LONG_WRITE_STATUS, 1, show_name(LONG_WRITE_STATUSES))
    cli.read("fw-version", "Camera firmware version", REG_FW_VERSION,
             FW_VERSION_REGS, show_fw_version)
    cli.read("serial-num-read", "Camera serial number", REG_SERIAL_NUM, 2,
             show_u32)
    cli.read("token-read", "Camera token", REG_TOKEN, TOKEN_REGS, show_text)
    cli.text("token-set", "Set camera token", REG_TOKEN, "token", 20,
             TOKEN_REGS)
    cli.read("fingerprint-read", "Camera fingerprint", REG_FINGERPRINT,
             FINGERPRINT_REGS, show_text)
    cli.trigger("reboot", "Reboot the camera", REG_REBOOT)
    cli.trigger("upgrade", "Start a camera firmware update", REG_UPGRADE)

    cli.topic("WiFi")
    cli.read("wifi-status", "WiFi status", REG_WIFI_STATUS, 1,
             show_name(WIFI_STATUSES))
    cli.read("wifi-ssid-read", "WiFi SSID", REG_SSID, SSID_REGS, show_text)
    cli.text("wifi-ssid-set", "Set WiFi SSID", REG_SSID, "ssid", 32)
    cli.text("wifi-pwd-set", "Set WiFi password", REG_PASSWORD, "password", 63)
    cli.trigger("wifi-connect", "Connect with the stored SSID and password",
                REG_WIFI_CONNECT)
    cli.read("wifi-read-ip", "WiFi IP address", REG_WIFI_IP, 2, show_ipv4)
    cli.read("wifi-read-mac", "WiFi MAC address", REG_WIFI_MAC, 3, show_mac)

    cli.topic("Ethernet")
    cli.read("eth-status", "Ethernet status", REG_ETH_STATUS, 1,
             show_name(ETH_STATUSES))
    cli.read("eth-read-ip", "Ethernet IP address", REG_ETH_IP, 2, show_ipv4)
    cli.read("eth-read-mac", "Ethernet MAC address", REG_ETH_MAC, 3, show_mac)

    cli.topic("SD card")
    cli.read("sd-status", "SD card status", REG_SD_CARD_STATUS, 1,
             show_name(SD_CARD_STATUSES))
    cli.read("sd-card-size", "SD card space", REG_SD_CARD_SPACE, 6,
             show_sd_space)

    cli.topic("Image, audio and streaming")
    cli.read("ir-read", "IR mode", REG_IR_MODE, 1, show_name(IR_MODE_NAMES))
    cli.choice("ir", "Set IR mode", REG_IR_MODE, "mode", IR_MODES)
    cli.read("volume-read", "Speaker volume", REG_VOLUME, 1,
             show_with_unit("%"))
    cli.number("volume-set", "Set speaker volume", REG_VOLUME, "percent",
               int_in_range(5, 100))
    cli.read("rtsp-read", "RTSP server", REG_RTSP, 1, show_name(ON_OFF_NAMES))
    cli.choice("rtsp-set", "Switch the RTSP server", REG_RTSP, "state", ON_OFF)
    cli.read("webrtc-read", "WebRTC", REG_WEBRTC, 1, show_name(ON_OFF_NAMES))
    cli.choice("webrtc-set", "Switch WebRTC", REG_WEBRTC, "state", ON_OFF)
    cli.read("snapshot-interval-read", "Snapshot upload interval",
             REG_PHOTO_INTERVAL, 1, show_with_unit("s"))
    cli.number("snapshot-interval-set", "Set snapshot upload interval",
               REG_PHOTO_INTERVAL, "seconds", int_in_range(10, 600))

    cli.topic("Timelapse")
    cli.read("timelapse-enable-get", "Timelapse enabled", REG_TIMELAPSE_ENABLE,
             1, show_name(ON_OFF_NAMES))
    cli.choice("timelapse-enable-set", "Switch timelapse; off makes the video",
               REG_TIMELAPSE_ENABLE, "state", ON_OFF)
    cli.read("timelapse-mode-read", "Timelapse mode", REG_TIMELAPSE_MODE, 1,
             show_name(TIMELAPSE_MODE_NAMES))
    cli.choice("timelapse-mode-set", "Set timelapse mode", REG_TIMELAPSE_MODE,
               "mode", TIMELAPSE_MODES)
    cli.trigger("timelapse-trigger", "Take a timelapse photo",
                REG_TIMELAPSE_TAKE_PHOTO)
    cli.number("timelapse-change-z", "Take a timelapse photo at a Z height",
               REG_TIMELAPSE_CHANGE_Z, "mm", mm_in_range(0.01, 33.0))
    cli.read("timelapse-jobname-read", "Timelapse job name",
             REG_TIMELAPSE_JOB_NAME, JOB_NAME_REGS, show_text)
    cli.text("timelapse-jobname-set", "Set timelapse job name",
             REG_TIMELAPSE_JOB_NAME, "jobname", 64)
    cli.read("timelapse-video-status", "Timelapse video status",
             REG_TIMELAPSE_VIDEO_STATUS, 1, show_name(VIDEO_STATUSES))

    cli.topic("Printer")
    cli.choice("printing-status-set", "Send the printer status",
               REG_PRINTING_STATUS, "status", PRINTING_STATUSES)
    trigger_ai = cli.add("trigger-ai",
                         "Trigger AI capture at the head position",
                         write_trigger_ai, REG_TRIGGER_AI)
    for axis in "xyz":
        trigger_ai.add_argument(axis,
                                type=mm_in_range(0, 655.35),
                                help=f"{axis.upper()} position in mm")

    return cli.build()


def main() -> int:
    args = build_parser().parse_args()
    return 0 if args.run(args) else 1


if __name__ == "__main__":
    raise SystemExit(main())
