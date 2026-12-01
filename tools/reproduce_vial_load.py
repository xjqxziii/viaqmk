#!/usr/bin/env python3
"""Run Vial's full sideload sequence against each 6095 receiver interface."""

import json
import pathlib
import re
import struct
import sys
import time
import traceback
import types

import hid

MSG_LEN = 32


def hid_send(device, message, retries=1):
    request = message[:6].hex(" ")
    started = time.monotonic()
    message += b"\x00" * (MSG_LEN - len(message))
    for attempt in range(retries):
        if attempt:
            time.sleep(0.5)
        if device.write(b"\x00" + message) != MSG_LEN + 1:
            continue
        response = bytes(device.read(MSG_LEN, timeout_ms=500))
        if response:
            if attempt:
                print(
                    f"Request {request} succeeded after {attempt + 1} attempts "
                    f"({time.monotonic() - started:.1f}s)",
                    flush=True,
                )
            return response
    print(f"Request {request} failed after {retries} attempts", flush=True)
    raise RuntimeError("failed to communicate with the device")


util = types.ModuleType("util")
util.MSG_LEN = MSG_LEN
util.hid_send = hid_send
util.chunks = lambda data, size: (data[index : index + size] for index in range(0, len(data), size))
util.tr = lambda _context, text: text
util.pad_for_vibl = lambda message: message + b"\x00" * (64 - len(message))
sys.modules["util"] = util

unlocker = types.ModuleType("unlocker")


class Unlocker:
    @staticmethod
    def unlock(_keyboard):
        raise RuntimeError("unexpected unlock request during read-only probe")


unlocker.Unlocker = Unlocker
sys.modules["unlocker"] = unlocker

macro_action_ui = types.ModuleType("macro.macro_action_ui")
macro_action_ui.tag_to_action = {}
sys.modules["macro.macro_action_ui"] = macro_action_ui

VIAL_SOURCE = pathlib.Path("/tmp/vial-gui/src/main/python")
sys.path.insert(0, str(VIAL_SOURCE))

from protocol.keyboard_comm import Keyboard  # noqa: E402
from editor.qmk_settings import QmkSettings  # noqa: E402

QmkSettings.qsid_fields = {}


def expected_definition():
    header = pathlib.Path(
        "/tmp/vial-qmk-dd43959/.build/obj_rule60_trimode_6095_vial_trimode/"
        "src/vial_generated_keyboard_definition.h"
    ).read_text()
    return bytes(int(value, 16) for value in re.findall(r"0x([0-9A-Fa-f]{2})", header))


def check_definition(device, web_sequence=False):
    expected = expected_definition()
    if web_sequence:
        for request in (b"\xFE\x00", b"\x01", b"\xFE\x00"):
            response = hid_send(device, request, retries=20)
            print(
                f"Web preflight {request.hex(' ')} -> {response[:12].hex(' ')}",
                flush=True,
            )
    size = struct.unpack("<I", hid_send(device, b"\xFE\x01", retries=20)[:4])[0]
    print(f"Definition size: device {size}, build {len(expected)}", flush=True)
    actual = bytearray()
    for block in range((size + MSG_LEN - 1) // MSG_LEN):
        response = hid_send(device, struct.pack("<BBI", 0xFE, 0x02, block), retries=20)
        wanted = expected[block * MSG_LEN : (block + 1) * MSG_LEN]
        got = response[: len(wanted)]
        if got != wanted:
            print(
                f"Definition block {block} mismatch\n"
                f"  expected {wanted.hex(' ')}\n"
                f"  received {got.hex(' ')}",
                flush=True,
            )
        actual += got
    print(f"Definition byte mismatches: {sum(a != b for a, b in zip(actual, expected))}", flush=True)


def main():
    sideload = "--sideload" in sys.argv[1:]
    definition_check = "--definition-check" in sys.argv[1:]
    web_sequence = "--web-sequence" in sys.argv[1:]
    definition = (
        json.loads(pathlib.Path("6095-2.4G-VIA.json").read_text())
        if sideload
        else None
    )
    candidates = [
        descriptor
        for descriptor in hid.enumerate(0x0C45, 0xFEFE)
        if descriptor["usage_page"] == 0xFF60 and descriptor["usage"] == 0x61
        and descriptor.get("interface_number") == 3
    ]
    candidates.sort(key=lambda descriptor: descriptor.get("interface_number", 255))
    if not candidates:
        print("No 6095 receiver Raw HID interfaces found.")
        return 1

    verified = 0
    for descriptor in candidates:
        print(
            f"Trying interface {descriptor.get('interface_number')}, "
            f"path {descriptor['path']!r}",
            flush=True,
        )
        device = hid.device()
        try:
            device.open_path(descriptor["path"])
            if definition_check:
                check_definition(device, web_sequence)
                verified += 1
                continue
            keyboard = Keyboard(device)
            keyboard.reload(definition)
            missing_keys = [
                (0, key.row, key.col)
                for key in keyboard.keys
                if (0, key.row, key.col) not in keyboard.layout
            ]
            missing_encoders = [
                (0, key.encoder_idx, key.encoder_dir)
                for key in keyboard.encoders
                if (0, key.encoder_idx, key.encoder_dir) not in keyboard.encoder_layout
            ]
            print(
                f"Loaded {'sideloaded VIA' if sideload else 'native Vial'} "
                f"{keyboard.via_protocol}/{keyboard.vial_protocol}, "
                f"{keyboard.layers} layers, "
                f"{len(keyboard.layout)} matrix entries, "
                f"missing keys {missing_keys}, missing encoders {missing_encoders}"
            )
            verified += 1
            if not sideload:
                break
        except Exception:
            traceback.print_exc()
        finally:
            device.close()
    return 0 if verified else 1


if __name__ == "__main__":
    raise SystemExit(main())
