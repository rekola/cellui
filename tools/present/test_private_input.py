"""No compositor, bus, display, or real input. Run with /usr/bin/python3."""
import io
import os
import unittest
from unittest.mock import Mock, patch

import private_input as trial


class PrivateTest(unittest.TestCase):
    def test_refuse_inherited_display_or_host_devices(self):
        env = dict(XDG_RUNTIME_DIR="/run/b1", DBUS_SESSION_BUS_ADDRESS="mock")
        for extra in [{"WAYLAND_SOCKET": "3"}, {"WAYLAND_DISPLAY": "wayland-0"},
                      {"DISPLAY": ":1"}, {"XDG_RUNTIME_DIR": "/run/user/1000"}]:
            with patch.dict(os.environ, dict(env, **extra), clear=True), \
                    patch.object(trial.Path, "exists", return_value=False), self.assertRaises(RuntimeError):
                trial.require_private()
        with patch.dict(os.environ, env, clear=True), patch.object(trial.Path, "exists", return_value=True):
            with self.assertRaises(RuntimeError):
                trial.require_private()

    def test_wrong_owner_never_gets_a_session(self):
        bus = Mock()
        bus.call_sync.return_value.unpack.side_effect = [(True,), (":1.5",), (99,)]
        with patch.object(trial.Path, "is_socket", return_value=True), self.assertRaisesRegex(RuntimeError, "owner"):
            trial.bind_owner(bus, Mock(pid=42, poll=lambda: None))
        self.assertEqual([c.args[3] for c in bus.call_sync.call_args_list],
                         ["NameHasOwner", "GetNameOwner", "GetConnectionUnixProcessID"])

    def test_focus_loss_closes_pipe(self):
        client = Mock()
        client.poll.return_value = None
        client.wait.return_value = 0
        log = io.StringIO("1 frame=1 scene=1\nfocus 1\ninput 2 768 4\ninput 3 769 4\n"
                          "focus 0\ninput driver disconnected\nframes=1\n")
        send = Mock()
        trial.exercise(client, log, send)
        self.assertEqual([c.args[-1] for c in send.call_args_list if c.args[0] == "NotifyKeyboardKeycode"],
                         [True, False])
        client.stdin.close.assert_called_once()
        client.kill.assert_not_called()

    def test_missing_focus_never_sends_keys(self):
        client = Mock()
        client.poll.return_value = None
        client.wait.return_value = 0
        send = Mock()
        with patch.object(trial.time, "monotonic", side_effect=[0, 0, 9]), self.assertRaisesRegex(RuntimeError, "focus"):
            trial.exercise(client, io.StringIO("1 frame=1 scene=1\n"), send)
        self.assertTrue(all(c.args[0] == "NotifyPointerMotionRelative" for c in send.call_args_list))
        client.stdin.close.assert_called_once()

    def test_check_export_before_destruction(self):
        trace = """get_xdg_surface(new id xdg_surface#2, wl_surface#1)
xdg_surface#2.get_toplevel(new id xdg_toplevel#3)
export_toplevel(new id zxdg_exported_v2#4, wl_surface#1)
wl_surface#1.attach(wl_buffer#5, 0, 0)
wl_surface#1.attach(nil, 0, 0)
xdg_toplevel#3.destroy()
xdg_surface#2.destroy()
zxdg_exported_v2#4.destroy()
wl_surface#1.destroy()
"""
        for marker in ("@", "#"):
            self.assertEqual(trial.withdrawal(trace.replace("#", marker)), 1)
        for missing in ("wl_surface#1.attach(nil", "zxdg_exported_v2#4.destroy()", "xdg_toplevel#3.destroy()"):
            with self.assertRaises(RuntimeError):
                trial.withdrawal(trace.replace(missing, ""))


if __name__ == "__main__":
    unittest.main()
