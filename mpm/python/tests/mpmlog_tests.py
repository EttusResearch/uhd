#
# Copyright 2026 Ettus Research, a National Instruments Brand
#
# SPDX-License-Identifier: GPL-3.0-or-later
#
"""Tests for MPM security-event logging and destination-aware routing."""

import configparser
import logging
import sys
import types
import unittest
from unittest.mock import MagicMock, mock_open, patch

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
                    "security_event_logging_target": "journal",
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

    def test_journal_target_preference_from_config(self):
        from usrp_mpm.prefs import _MPMPrefs

        config_data = (
            "[mpm]\nsecurity_event_logging_enabled=true\n" "security_event_logging_target=journal\n"
        )
        with patch("builtins.open", mock_open(read_data=config_data)):
            prefs = _MPMPrefs()

        self.assertEqual(prefs.get_security_event_logging_target(), "journal")
        self.assertTrue(prefs.getboolean("mpm", "security_event_logging_enabled"))

    def test_journal_is_the_default_security_event_target(self):
        from usrp_mpm.prefs import _MPMPrefs

        prefs = _MPMPrefs()
        self.assertEqual(prefs.get_security_event_logging_target(), "journal")

    def test_journal_handler_initialization_failure_falls_back_to_stderr(self):
        journal_module = types.ModuleType("systemd.journal")
        journal_module.JournalHandler = MagicMock(side_effect=OSError("unavailable"))
        systemd_module = types.ModuleType("systemd")
        systemd_module.__path__ = []
        self.prefs.get_security_event_logging_target = lambda: "journal"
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
        handler.socket = object()
        with patch("usrp_mpm.mpmlog.handlers.SysLogHandler", return_value=handler):
            self.assertIs(mpmlog._make_syslog_security_handler(), handler)

        record = logging.LogRecord(
            "MPM.security-test", logging.INFO, "", 1, "claim accepted", (), None
        )
        self.assertEqual(
            handler.format(record),
            "[MPM.security-test] [usrp-audit] UHD_SECURITY_EVENT=1 claim accepted",
        )

    def test_journal_handler_initialization_failure_uses_syslog(self):
        journal_module = types.ModuleType("systemd.journal")
        journal_module.JournalHandler = MagicMock(side_effect=OSError("unavailable"))
        systemd_module = types.ModuleType("systemd")
        systemd_module.__path__ = []
        syslog_handler = CaptureHandler("syslog")
        self.prefs.get_security_event_logging_target = lambda: "journal"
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
        self.prefs.get_security_event_logging_target = lambda: "journal"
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


if __name__ == "__main__":
    unittest.main()
