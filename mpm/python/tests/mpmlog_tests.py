#
# Copyright 2026 Ettus Research, a National Instruments Brand
#
# SPDX-License-Identifier: GPL-3.0-or-later
#
"""Tests for MPM security-event logging and destination-aware routing."""

import configparser
import importlib.util
import logging
import sys
import threading
import types
import unittest
from contextlib import ExitStack
from unittest.mock import MagicMock, Mock, mock_open, patch

import usrp_mpm
from usrp_mpm import mpmlog


class CaptureHandler(logging.Handler):
    """Collect records for one test output."""

    def __init__(self, destination):
        logging.Handler.__init__(self, level=mpmlog.TRACE)
        self.destination = destination
        self.records = []

    def emit(self, record):
        self.records.append(record)


class FailingHandler(CaptureHandler):
    """Simulate a security-event destination that cannot accept a record."""

    def emit(self, record):
        raise OSError("test sink unavailable")


class TestMpmSecurityLogging(unittest.TestCase):
    """Exercise security emission independently from diagnostic filtering."""

    def setUp(self):
        self._old_logger = mpmlog.LOGGER
        self.prefs = configparser.ConfigParser()
        self.prefs.read_dict(
            {
                "mpm": {
                    "log_buf_size": "10",
                    "log_level": "info",
                    "security_event_logging_enabled": "true",
                }
            }
        )
        self.prefs_patch = patch("usrp_mpm.prefs.get_prefs", return_value=self.prefs)
        self.prefs_patch.start()
        self.logger = mpmlog.MPMLogger("MPM.security-test")
        self.logger.propagate = False
        self.logger.setLevel(logging.WARNING)
        self.security_handler = CaptureHandler("security-target")
        self.logger.security_event_handlers = [self.security_handler]
        mpmlog.LOGGER = self.logger

    def tearDown(self):
        self.prefs_patch.stop()
        mpmlog.LOGGER = self._old_logger

    def test_security_event_bypasses_diagnostic_threshold(self):
        self.logger.info("SECURITY_EVENT DEVICE.CLAIMED", security_event=True)

        self.assertEqual(len(self.security_handler.records), 1)
        self.assertEqual(
            self.security_handler.records[0].getMessage(),
            "SECURITY_EVENT DEVICE.CLAIMED",
        )
        self.assertEqual(self.security_handler.records[0].levelno, logging.INFO)

    def test_security_and_diagnostic_paths_both_emit_to_same_sink(self):
        diagnostic = CaptureHandler("security-target")
        self.logger.addHandler(diagnostic)
        self.logger.setLevel(logging.INFO)

        self.logger.info("Claimed from: host, Session ID: UHD", security_event=True)

        self.assertEqual(len(self.security_handler.records), 1)
        self.assertEqual(len(diagnostic.records), 1)

    def test_security_formatter_marks_copy_as_audit(self):
        self.security_handler.setFormatter(logging.Formatter("[%(name)s] [usrp-audit] %(message)s"))
        self.logger.info("Claimed from: host, Session ID: UHD", security_event=True)

        self.assertEqual(
            self.security_handler.format(self.security_handler.records[0]),
            "[MPM.security-test] [usrp-audit] Claimed from: host, Session ID: UHD",
        )

    def test_disabled_security_logging_preserves_diagnostic_mirror(self):
        self.prefs.set("mpm", "security_event_logging_enabled", "false")
        diagnostic = CaptureHandler("diagnostic-target")
        self.logger.addHandler(diagnostic)
        self.logger.setLevel(logging.INFO)

        self.logger.info("ordinary diagnostic", security_event=True)

        self.assertEqual(self.security_handler.records, [])
        self.assertEqual(len(diagnostic.records), 1)

    def test_calls_without_security_flag_keep_normal_behavior(self):
        diagnostic = CaptureHandler("diagnostic-target")
        self.logger.addHandler(diagnostic)
        self.logger.setLevel(logging.INFO)

        self.logger.info("ordinary diagnostic")

        self.assertEqual(self.security_handler.records, [])
        self.assertEqual(len(diagnostic.records), 1)

    def test_sink_failure_does_not_escape_logger_call(self):
        self.logger.security_event_handlers = [FailingHandler("broken-target")]

        self.logger.info("SECURITY_EVENT DEVICE.CLAIMED", security_event=True)

        self.assertEqual(
            list(self.logger.security_event_errors),
            [{"error_type": "OSError"}],
        )

    def test_caller_metadata_for_all_logging_methods(self):
        diagnostic = CaptureHandler("diagnostic-target")
        self.logger.addHandler(diagnostic)
        for enabled in (False, True):
            self.logger.setLevel(mpmlog.TRACE if enabled else logging.CRITICAL + 1)
            # This directly constructed logger is not registered with the
            # manager, whose setLevel cache invalidation would normally apply.
            self.logger.__dict__.get("_cache", {}).clear()
            for name in ("trace", "debug", "info", "warning", "error", "critical", "log"):
                with self.subTest(enabled=enabled, method=name):
                    diagnostic.records.clear()
                    self.security_handler.records.clear()
                    method = getattr(self.logger, name)
                    args = (logging.INFO, "event") if name == "log" else ("event",)
                    expected_line = sys._getframe().f_lineno + 1
                    method(*args, security_event=True)
                    records = self.security_handler.records + diagnostic.records
                    self.assertEqual(len(records), 2 if enabled else 1)
                    for record in records:
                        self.assertEqual(record.pathname, __file__)
                        self.assertEqual(record.lineno, expected_line)
                        self.assertEqual(
                            record.funcName, "test_caller_metadata_for_all_logging_methods"
                        )

    def test_python37_logging_signatures(self):
        # Enforce the old signatures even when running on a newer interpreter.
        original_find_caller = self.logger.findCaller

        def legacy_log(level, msg, args, exc_info=None, extra=None, stack_info=False):
            original_find_caller(stack_info)

        with patch.object(self.logger, "_log", side_effect=legacy_log) as log_call:
            with patch.object(
                self.logger, "findCaller", side_effect=original_find_caller
            ) as find_call:
                self.logger.setLevel(logging.INFO)
                self.logger.info("diagnostic")
                self.logger.info("security", security_event=True)
                self.assertEqual(log_call.call_count, 2)
                find_call.assert_called_once_with(False, 1)
        self.assertEqual(len(self.security_handler.records), 1)

    def test_diagnostic_exception_extra_and_stack_info(self):
        diagnostic = CaptureHandler("diagnostic-target")
        self.logger.addHandler(diagnostic)
        self.logger.setLevel(logging.INFO)
        try:
            raise ValueError("test error")
        except ValueError:
            expected_line = sys._getframe().f_lineno + 1
            self.logger.exception("failed", extra={"operation": "test"}, stack_info=True)
        record = diagnostic.records[0]
        self.assertEqual(record.lineno, expected_line)
        self.assertEqual(record.pathname, __file__)
        self.assertEqual(record.funcName, "test_diagnostic_exception_extra_and_stack_info")
        self.assertIs(record.exc_info[0], ValueError)
        self.assertEqual(record.operation, "test")
        self.assertTrue(record.stack_info.startswith("Stack (most recent call last):\n"))

    @unittest.skipIf(sys.version_info < (3, 8), "Logger._log gained stacklevel in Python 3.8")
    def test_explicit_stacklevel_matches_both_routes(self):
        diagnostic = CaptureHandler("diagnostic-target")
        self.logger.addHandler(diagnostic)
        self.logger.setLevel(logging.INFO)

        def application_wrapper():
            self.logger.info("event", security_event=True, stacklevel=2)

        expected_line = sys._getframe().f_lineno + 1
        application_wrapper()
        for record in self.security_handler.records + diagnostic.records:
            self.assertEqual(record.pathname, __file__)
            self.assertEqual(record.lineno, expected_line)
            self.assertEqual(record.funcName, "test_explicit_stacklevel_matches_both_routes")

    def test_security_logging_enabled_preference_from_config(self):
        from usrp_mpm.prefs import _MPMPrefs

        config_data = "[mpm]\nsecurity_event_logging_enabled=false\n"
        with patch("builtins.open", mock_open(read_data=config_data)):
            prefs = _MPMPrefs()

        self.assertFalse(prefs.getboolean("mpm", "security_event_logging_enabled"))

    def test_security_logging_enabled_by_default(self):
        from usrp_mpm.prefs import _MPMPrefs

        with patch.object(_MPMPrefs, "read", return_value=[]):
            prefs = _MPMPrefs()
        self.assertTrue(prefs.getboolean("mpm", "security_event_logging_enabled"))

    def test_journal_handler_initialization_failure_falls_back_to_stderr(self):
        journal_module = types.ModuleType("systemd.journal")
        journal_module.JournalHandler = MagicMock(side_effect=OSError("unavailable"))
        systemd_module = types.ModuleType("systemd")
        systemd_module.__path__ = []
        self.prefs.get_log_level = lambda: logging.INFO
        self.prefs.get_log_errors = lambda: []

        with patch.dict(
            sys.modules,
            {"systemd": systemd_module, "systemd.journal": journal_module},
        ):
            with patch(
                "usrp_mpm.mpmlog._make_syslog_security_handler",
                side_effect=OSError("syslog unavailable"),
            ):
                with patch("usrp_mpm.mpmlog.logging.StreamHandler") as stream_handler:
                    stream_handler.return_value = CaptureHandler("stderr")
                    with patch("usrp_mpm.mpmlog.logging.getLogger", return_value=self.logger):
                        with patch("usrp_mpm.prefs.get_prefs", return_value=self.prefs):
                            self.logger.security_event_handlers = []
                            mpmlog.LOGGER = None
                            mpmlog.get_main_logger(
                                use_console=False,
                                use_journal=False,
                                use_logbuf=False,
                            )

        self.assertEqual(len(self.logger.security_event_handlers), 1)
        self.assertEqual(
            self.logger.security_event_handlers[0].destination,
            "stderr",
        )
        self.logger.info("claim accepted", security_event=True)
        handler = self.logger.security_event_handlers[0]
        self.assertEqual(
            handler.format(handler.records[0]),
            "[MPM.security-test] [usrp-audit] UHD_SECURITY_EVENT=1 claim accepted",
        )

    def test_syslog_security_handler_formatter(self):
        handler = CaptureHandler("syslog")
        handler.socket = MagicMock()
        handler.socket.fileno.return_value = 1
        with patch("usrp_mpm.mpmlog.handlers.SysLogHandler", return_value=handler):
            self.assertIs(mpmlog._make_syslog_security_handler(), handler)

        record = logging.LogRecord(
            "MPM.security-test", logging.INFO, "", 1, "claim accepted", (), None
        )
        self.assertEqual(
            handler.format(record),
            "[MPM.security-test] [usrp-audit] UHD_SECURITY_EVENT=1 claim accepted",
        )

    def test_syslog_security_handler_rejects_closed_socket(self):
        handler = CaptureHandler("syslog")
        handler.socket = MagicMock()
        handler.socket.fileno.return_value = -1
        with patch("usrp_mpm.mpmlog.handlers.SysLogHandler", return_value=handler):
            with self.assertRaises(OSError):
                mpmlog._make_syslog_security_handler()

    def test_journal_handler_initialization_failure_uses_syslog(self):
        journal_module = types.ModuleType("systemd.journal")
        journal_module.JournalHandler = MagicMock(side_effect=OSError("unavailable"))
        systemd_module = types.ModuleType("systemd")
        systemd_module.__path__ = []
        syslog_handler = CaptureHandler("syslog")
        self.prefs.get_log_level = lambda: logging.INFO
        self.prefs.get_log_errors = lambda: []

        with patch.dict(
            sys.modules,
            {"systemd": systemd_module, "systemd.journal": journal_module},
        ):
            with patch(
                "usrp_mpm.mpmlog._make_syslog_security_handler",
                return_value=syslog_handler,
            ) as make_syslog_handler:
                with patch("usrp_mpm.mpmlog.logging.getLogger", return_value=self.logger):
                    with patch("usrp_mpm.prefs.get_prefs", return_value=self.prefs):
                        self.logger.security_event_handlers = []
                        mpmlog.LOGGER = None
                        mpmlog.get_main_logger(
                            use_console=False,
                            use_journal=False,
                            use_logbuf=False,
                        )

        make_syslog_handler.assert_called_once_with()
        self.assertEqual(self.logger.security_event_handlers, [syslog_handler])

    def test_journal_security_handler_has_structured_event_marker(self):
        journal_module = types.ModuleType("systemd.journal")
        journal_handler = CaptureHandler("journal")
        journal_module.JournalHandler = MagicMock(return_value=journal_handler)
        systemd_module = types.ModuleType("systemd")
        systemd_module.__path__ = []
        self.prefs.get_log_level = lambda: logging.INFO
        self.prefs.get_log_errors = lambda: []

        with patch.dict(
            sys.modules,
            {"systemd": systemd_module, "systemd.journal": journal_module},
        ):
            with patch("usrp_mpm.mpmlog.logging.getLogger", return_value=self.logger):
                with patch("usrp_mpm.prefs.get_prefs", return_value=self.prefs):
                    self.logger.security_event_handlers = []
                    mpmlog.LOGGER = None
                    mpmlog.get_main_logger(
                        use_console=False,
                        use_journal=False,
                        use_logbuf=False,
                    )

        journal_module.JournalHandler.assert_called_once_with(
            SYSLOG_IDENTIFIER="usrp_hwd", UHD_SECURITY_EVENT="1"
        )
        self.assertIn(journal_handler, self.logger.security_event_handlers)
        self.logger.info("claim accepted", security_event=True)
        self.assertEqual(
            journal_handler.format(journal_handler.records[0]),
            "[MPM.security-test] [usrp-audit] claim accepted",
        )


class RpcAborted(Exception):
    """Simulate the exception raised by a gRPC context abort."""


class TestRpcSecurityEvents(unittest.TestCase):
    """Exercise RPC denial logging without a server or RPC runtime dependencies."""

    @classmethod
    def setUpClass(cls):
        # Exercise the real RPC methods, but not gRPC transport or protobuf behavior.
        # Load the real RPC server module under a private name, while replacing
        # its network/runtime dependencies. This avoids gevent monkey-patching
        # the test runner and does not require generated protobuf modules.
        # Resolve the source from the active package (source tree or build tree).
        rpc_spec = importlib.util.find_spec("usrp_mpm.rpc_server")
        spec = importlib.util.spec_from_file_location(
            "usrp_mpm._rpc_security_test", rpc_spec.origin
        )
        rpc_server = importlib.util.module_from_spec(spec)

        # Provide only the import-time interfaces used by rpc_server. Its real
        # methods still run, but no actual gRPC or gevent initialization occurs.
        grpc = types.ModuleType("grpc")
        grpc.GenericRpcHandler = object
        grpc.StatusCode = types.SimpleNamespace(UNAUTHENTICATED=object())
        grpc._cython = types.ModuleType("grpc._cython")
        grpc._cython.cygrpc = types.ModuleType("grpc._cython.cygrpc")
        grpc._cython.cygrpc.init_grpc_gevent = Mock()
        gevent = types.ModuleType("gevent")
        gevent.Greenlet = Mock()
        gevent.monkey = types.SimpleNamespace(patch_all=Mock())
        gevent.spawn_later = Mock()
        pb_utils = types.ModuleType("usrp_mpm.pb_utils")
        pb2 = types.ModuleType("usrp_mpm.mpm_server_pb2")
        pb2_grpc = types.ModuleType("usrp_mpm.mpm_server_pb2_grpc")
        pb2_grpc.MpmServerServiceServicer = object
        mpmutils = types.ModuleType("usrp_mpm.mpmutils")
        mpmutils.register_chained_signal_handler = Mock()
        mpmutils.set_proc_title = Mock()
        # Token validation needs the same string-to-bytes conversion as MPM.
        mpmutils.to_binary_str = lambda value: (
            value.encode("utf-8") if isinstance(value, str) else bytes(value)
        )
        sys_utils = types.ModuleType("usrp_mpm.sys_utils")
        sys_utils.net = Mock()
        sys_utils.watchdog = Mock()
        modules = {
            "grpc": grpc,
            "grpc._cython": grpc._cython,
            "grpc._cython.cygrpc": grpc._cython.cygrpc,
            "gevent": gevent,
            "usrp_mpm.pb_utils": pb_utils,
            "usrp_mpm.mpm_server_pb2": pb2,
            "usrp_mpm.mpm_server_pb2_grpc": pb2_grpc,
            "usrp_mpm.mpmutils": mpmutils,
            "usrp_mpm.sys_utils": sys_utils,
        }
        # Temporarily replace import cache entries and package attributes so
        # imports resolve to the stubs even if real modules were loaded earlier.
        # ExitStack restores both after execution, including on import failure.
        with ExitStack() as stack:
            stack.enter_context(patch.dict(sys.modules, modules))
            for name, module in (
                ("pb_utils", pb_utils),
                ("mpm_server_pb2", pb2),
                ("mpm_server_pb2_grpc", pb2_grpc),
            ):
                stack.enter_context(patch.object(usrp_mpm, name, module, create=True))
            spec.loader.exec_module(rpc_server)
        # Leaving the with block restores the original imports and package attributes.
        # The privately loaded module retains its stub references for the tests.
        cls.rpc_server = rpc_server
        cls.unauthenticated = grpc.StatusCode.UNAUTHENTICATED

    def setUp(self):
        self.server = self.rpc_server.MPMServer.__new__(self.rpc_server.MPMServer)
        self.server.log = Mock()
        self.server._client_info = types.SimpleNamespace(host="192.0.2.10", port=12345)
        self.server._state = types.SimpleNamespace(
            claim_status=types.SimpleNamespace(value=True),
            claim_token=types.SimpleNamespace(value=b"validtoken123456"),
            lock=threading.Lock(),
        )
        self.context = Mock()
        self.context.abort.side_effect = RpcAborted

    def test_missing_token_is_logged_and_denied(self):
        with self.assertRaises(RpcAborted):
            self.server._unpack_args_check_token("Init", {}, self.context)

        self.context.abort.assert_called_once_with(self.unauthenticated, "Missing token!")
        self.server.log.trace.assert_called_once_with(
            "RPC access denied: method=%s, peer=%s, reason=missing token",
            "Init",
            "192.0.2.10",
            security_event=True,
        )

    def test_invalid_token_is_logged_without_token_and_denied(self):
        token = "bad-secret-token"
        with self.assertRaises(RpcAborted):
            self.server._unpack_args_check_token("Init", {"token": token}, self.context)

        self.context.abort.assert_called_once_with(self.unauthenticated, "Invalid token")
        security_calls = [
            call for call in self.server.log.trace.call_args_list if call[1].get("security_event")
        ]
        self.assertEqual(len(security_calls), 1)
        self.assertEqual(
            security_calls[0][0],
            ("RPC access denied: method=%s, peer=%s, reason=invalid token", "Init", "192.0.2.10"),
        )
        self.assertNotIn(token, repr(security_calls[0]))

    def test_valid_token_proceeds_without_security_event(self):
        result = self.server._unpack_args_check_token(
            "Init", {"token": "validtoken123456", "value": 42}, self.context
        )

        self.assertEqual(result, {"value": 42})
        self.context.abort.assert_not_called()
        self.assertFalse(
            any(call[1].get("security_event") for call in self.server.log.trace.call_args_list)
        )

    def test_double_claim_logs_after_releasing_lock(self):
        def verify_lock_released(*args, **kwargs):
            self.assertFalse(self.server._state.lock.locked())

        self.server.log.warning.side_effect = verify_lock_released
        with self.assertRaisesRegex(RuntimeError, "Double-claim"):
            self.server.claim("requesting session")

        self.server.log.warning.assert_called_once_with(
            "Claim rejected: device already claimed (from: %s)",
            "192.0.2.10",
            security_event=True,
        )
        self.assertTrue(self.server._state.claim_status.value)
        self.assertEqual(self.server._state.claim_token.value, b"validtoken123456")


if __name__ == "__main__":
    unittest.main()
