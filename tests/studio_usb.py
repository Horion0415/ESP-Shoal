# SPDX-License-Identifier: Apache-2.0
import struct
import sys
import unittest
import zlib
from pathlib import Path
from unittest.mock import Mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "simulator"))
from device import UploadInterrupted, board_profile, send_layout


class StudioUSBTests(unittest.TestCase):
    def test_board_identity_needs_no_storage(self):
        ser = Mock()
        ser.read_until.side_effect = [TimeoutError(), b"LAYOUTINFO 1024 600 esp32p4\n"]
        self.assertEqual(board_profile(ser), "esp32p4")
        self.assertEqual([c.args[0] for c in ser.write.call_args_list], [b"\nlayoutinfo\n"] * 2)
        ser.read_until.side_effect = TimeoutError()
        with self.assertRaises(TimeoutError):
            board_profile(ser)

    def test_layout_frames_and_activation(self):
        data = bytes(range(256)) * 17
        ser = Mock()
        ser.read_until.side_effect = [b"LAYOUT_READY\n", b"NAK\n", b"ACK\n", b"ACK\n", b"LAYOUT OK\n"]
        send_layout(ser, data)
        frames = [chunk + struct.pack("<I", zlib.crc32(chunk)) for chunk in (data[:4096], data[4096:])]
        self.assertEqual([c.args[0] for c in ser.write.call_args_list],
                         [f"layoutput {len(data)} {zlib.crc32(data):08x}\n".encode(), frames[0], frames[0], frames[1]])
        self.assertRaisesRegex(ValueError, "memory", self._send_replies, [b"LAYOUT ERR memory\n"])
        self.assertRaisesRegex(ValueError, "canvas", self._send_replies,
                               [b"LAYOUT_READY\n", b"ACK\n", b"LAYOUT ERR canvas\n"])

    @staticmethod
    def _send_replies(replies):
        ser = Mock()
        ser.read_until.side_effect = replies
        send_layout(ser, b"layout")

    def test_lost_ack_is_not_replayed(self):
        ser = Mock()
        ser.read_until.side_effect = [b"LAYOUT_READY\n", TimeoutError()]
        with self.assertRaises(UploadInterrupted):
            send_layout(ser, b"layout")
        self.assertEqual(ser.write.call_count, 2)


if __name__ == "__main__":
    unittest.main()
