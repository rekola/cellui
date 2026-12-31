"""Driver regression tests. No display, evdev package or input devices needed."""
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import MagicMock, patch

import input as driver


class InputGuardTests(unittest.TestCase):
    def setUp(self):
        self.env = dict(SDL_VIDEO_DRIVER="x11", XDG_SESSION_TYPE="x11")
        self.evdev = MagicMock()
        self.evdev.ecodes.KEY_ESC = 1
        self.evdev.ecodes.KEY_SPACE = 57
        modules = patch.dict(sys.modules, evdev=self.evdev)
        modules.start()
        self.addCleanup(modules.stop)

    def test_refuse_before_device_creation(self):
        for trial, overrides in [
            ("1", {}), ("5", {"SDL_VIDEO_DRIVER": "wayland"}),
            ("5", {"XDG_SESSION_TYPE": "wayland"}), ("5", {"XDG_SESSION_TYPE": ""}),
            ("5", {"WAYLAND_DISPLAY": "wayland-0"}), ("5", {"WAYLAND_SOCKET": "3"}),
        ]:
            with self.subTest(trial=trial, overrides=overrides), self.assertRaises(RuntimeError):
                driver.run(None, ["trial", trial], dict(self.env, **overrides))
        self.evdev.UInput.assert_not_called()

    def test_cancel_on_missing_or_lost_focus(self):
        with tempfile.TemporaryDirectory() as folder:
            log = Path(folder)/"trial.log"
            for ready in (False, True):
                with self.subTest(ready=ready), patch.object(driver.subprocess, "Popen") as launch:
                    child = launch.return_value.__enter__.return_value
                    child.poll.return_value = None
                    device = self.evdev.UInput.return_value.__enter__.return_value
                    device.reset_mock()

                    def report_focus(seconds):
                        with log.open("a") as out:
                            print("focus", int(ready and seconds == 5), file=out)

                    with patch.object(driver.time, "sleep", report_focus), self.assertRaisesRegex(RuntimeError, "focus"):
                        driver.run(log, ["trial", "5"], self.env)
                    self.assertEqual(device.write.call_count, int(ready))
                    child.stdin.close.assert_called_once()
                    child.kill.assert_not_called()
                    child.terminate.assert_not_called()


if __name__ == "__main__":
    unittest.main()
