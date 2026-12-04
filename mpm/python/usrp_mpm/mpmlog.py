#
# Copyright 2017 Ettus Research, a National Instruments Company
#
# SPDX-License-Identifier: GPL-3.0-or-later
#
"""
MPM Logging

MPM provides two logging paths (in Python logging terms, each path is
implemented by one or more ``logging.Handler`` instances):

* **Diagnostics:** Normal log calls are sent to the configured diagnostic
  handlers when their level is enabled. These handlers may write to the
  console, journald, or the in-memory log buffer.
* **Security events:** Calls marked with ``security_event=True`` are also sent
  to separately configured security-event handlers when
  ``security_event_logging_enabled`` is true. This path is independent of the
  diagnostic log level and destinations. Security-handler output is marked
    with ``[usrp-audit]`` so it can be distinguished from the diagnostic copy.

Processing::

    logger.info(message, security_event=True)
        ├─ security logging enabled? -> security-event handler(s), regardless
        │                              of diagnostic log level
        └─ diagnostic level enabled? -> normal diagnostic handler(s)

The default security-event target is journald. If its handler cannot be
initialized, MPM tries the system syslog socket and then falls back to stderr
if syslog setup also fails. This is a setup-time fallback only; runtime syslog
send failures are not detected. Journald may also receive the diagnostic copy,
for example when MPM runs as a systemd service and stdout/stderr are captured.
In that case, two entries are expected; ``[usrp-audit]`` identifies the
security-event copy.

Settings are read from ``/etc/uhd/mpm.conf`` at MPM startup. The default
security-event settings are enabled, with journald as the target. Set
``security_event_logging_enabled=false`` to disable the security-event path, or
set ``security_event_logging_target=stderr`` to select stderr explicitly.
Diagnostic settings such as ``log_level`` remain independent. A successful
logging call does not guarantee durable persistence; that depends on the
configured destination and system logging setup.

Examples::

    logger.info("Device initialized")
        # Diagnostic handlers only, if INFO is enabled.

    logger.info("Claimed from: host, Session ID: UHD", security_event=True)
        # [usrp-audit] security-event copy if enabled, plus the normal diagnostic
        # copy if INFO is enabled. Both copies may appear in journald.
"""

from __future__ import print_function

import collections
import copy
import io
import logging
import traceback
from builtins import str
from logging import CRITICAL, DEBUG, ERROR, handlers, INFO, WARNING

# Colors
BOLD = str("\033[1m")
RED = str("\x1b[31m")
YELLOW = str("\x1b[33m")
GREEN = str("\x1b[32m")
PINK = str("\x1b[35m")
GREY = str("\x1b[90m")
RESET = str("\x1b[0m")

# Additional log level
TRACE = 1
LOGGER = None  # Logger singleton


# Handler classes
class ColorStreamHandler(logging.StreamHandler):
    """
    StreamHandler that prints colored output
    """

    def emit(self, record):
        """
        Prints record with colors.
        record is not modified.
        """
        record_ = copy.copy(record)
        levelno = record_.levelno
        if levelno >= CRITICAL:
            color = RED
        elif levelno >= ERROR:
            color = RED
        elif levelno >= WARNING:
            color = YELLOW
        elif levelno >= INFO:
            color = GREEN
        elif levelno >= DEBUG:
            color = PINK
        elif levelno >= TRACE:
            color = ""
        else:  # NOTSET and anything else
            color = RESET
        record_.msg = BOLD + color + str(record_.msg) + RESET
        logging.StreamHandler.emit(self, record_)


class LossyQueueHandler(handlers.QueueHandler):
    """
    Like QueueHandler, except it'll try and keep the youngest, not oldest,
    entries.
    """

    def enqueue(self, record):
        """
        Replaces logging.handlers.QueueHandler.enqueue()
        """
        self.queue.appendleft(record)


def _make_syslog_security_handler():
    """Create a Linux syslog security-event handler, or raise if unavailable."""
    handler = handlers.SysLogHandler(
        address="/dev/log", facility=handlers.SysLogHandler.LOG_AUTHPRIV
    )
    # SysLogHandler may swallow a failed Unix-socket connection during
    # construction, leaving the socket unset or closed. Treat either as
    # unavailable so logger setup can proceed to the stderr fallback.
    if handler.socket is None or handler.socket.fileno() < 0:
        handler.close()
        raise OSError("syslog socket /dev/log is unavailable")
    handler.setFormatter(
        logging.Formatter("[%(name)s] [usrp-audit] UHD_SECURITY_EVENT=1 %(message)s")
    )
    handler.setLevel(TRACE)
    return handler


# Logger setup
def get_main_logger(
    use_console=True,
    use_journal=False,
    use_logbuf=True,
    console_color=True,
    log_default_delta=0,
    use_security_console=None,
    use_security_journal=None,
):
    """
    Returns the top-level logger object. This is the only API call from this
    file that should be used outside.
    """
    global LOGGER
    if LOGGER is not None:
        return LOGGER
    logging.addLevelName(TRACE, "TRACE")
    logging.setLoggerClass(MPMLogger)
    LOGGER = logging.getLogger("MPM")
    LOGGER.security_event_handlers = []

    # Debug log handlers
    if use_console:
        console_handler = ColorStreamHandler() if console_color else logging.StreamHandler()
        console_formatter = logging.Formatter("[%(name)s] [%(levelname)s] %(message)s")
        console_handler.setFormatter(console_formatter)
        LOGGER.addHandler(console_handler)
    if use_journal:
        from systemd.journal import JournalHandler

        journal_handler = JournalHandler(SYSLOG_IDENTIFIER="usrp_hwd")
        journal_formatter = logging.Formatter("[%(levelname)s] [%(module)s] %(message)s")
        journal_handler.setFormatter(journal_formatter)
        LOGGER.addHandler(journal_handler)
    if use_logbuf:
        queue_handler = LossyQueueHandler(LOGGER.py_log_buf)
        LOGGER.addHandler(queue_handler)

    # Additional security log handlers
    from usrp_mpm import prefs

    mpm_prefs = prefs.get_prefs()
    target = mpm_prefs.get_security_event_logging_target()
    if use_security_console is None:
        use_security_console = target == "stderr"
    if use_security_journal is None:
        use_security_journal = target == "journal"
    if use_security_journal:
        try:
            from systemd.journal import JournalHandler

            handler = JournalHandler(SYSLOG_IDENTIFIER="usrp_hwd", UHD_SECURITY_EVENT="1")
        except Exception as error:  # pylint: disable=broad-except
            LOGGER.warning(
                "Security-event journald handler unavailable (%s); attempting syslog fallback",
                type(error).__name__,
            )
            try:
                handler = _make_syslog_security_handler()
            except Exception as syslog_error:  # pylint: disable=broad-except
                LOGGER.warning(
                    "Security-event syslog handler unavailable (%s); falling back to stderr",
                    type(syslog_error).__name__,
                )
                use_security_console = True
            else:
                LOGGER.security_event_handlers.append(handler)
        else:
            handler.setFormatter(logging.Formatter("[%(name)s] [usrp-audit] %(message)s"))
            handler.setLevel(TRACE)
            LOGGER.security_event_handlers.append(handler)
    if use_security_console:
        # Include the source logger name for identifying the security-event producer.
        handler = logging.StreamHandler()
        handler.setFormatter(
            logging.Formatter("[%(name)s] [usrp-audit] UHD_SECURITY_EVENT=1 %(message)s")
        )
        handler.setLevel(TRACE)
        LOGGER.security_event_handlers.append(handler)

    # Set default level:
    default_log_level = int(min(mpm_prefs.get_log_level() - log_default_delta * 10, CRITICAL))
    default_log_level = max(TRACE, default_log_level - (default_log_level % 10))
    LOGGER.setLevel(default_log_level)
    # Connect to C++ logging:
    if LOGGER.cpp_log_buf is not None:
        lib_logger = LOGGER.getChild("lib")

        def log_from_cpp():
            "Callback for logging from C++"
            log_level, component, message = LOGGER.cpp_log_buf.pop()
            if log_level:
                lib_logger.log(log_level, "[%s] %s", component, message.strip())

        LOGGER.cpp_log_buf.set_notify_callback(log_from_cpp)
    # Flush errors stuck in the prefs module:
    log = LOGGER.getChild("prefs")
    for err_msg in mpm_prefs.get_log_errors():
        log.error(err_msg)
    return LOGGER


# MPM logger implementation
class MPMLogger(logging.getLoggerClass()):
    """
    Extends the regular Python logging with level 'trace' (like UHD)
    """

    def __init__(self, *args, **kwargs):
        logging.Logger.__init__(self, *args, **kwargs)
        self.cpp_log_buf = None
        try:
            import usrp_mpm.libpyusrp_periphs as lib

            self.cpp_log_buf = lib.types.log_buf.make_singleton()
        except ImportError:
            pass
        from usrp_mpm import prefs

        self.py_log_buf = collections.deque(maxlen=prefs.get_prefs().getint("mpm", "log_buf_size"))
        self.security_event_errors = collections.deque(maxlen=32)

    def trace(self, msg, *args, **kwargs):
        """Log at the MPM TRACE level."""
        self._dispatch(TRACE, msg, *args, **kwargs)

    def debug(self, msg, *args, **kwargs):
        self._dispatch(DEBUG, msg, *args, **kwargs)

    def info(self, msg, *args, **kwargs):
        self._dispatch(INFO, msg, *args, **kwargs)

    def warning(self, msg, *args, **kwargs):
        self._dispatch(WARNING, msg, *args, **kwargs)

    def error(self, msg, *args, **kwargs):
        self._dispatch(ERROR, msg, *args, **kwargs)

    def critical(self, msg, *args, **kwargs):
        self._dispatch(CRITICAL, msg, *args, **kwargs)

    def log(self, level, msg, *args, **kwargs):
        self._dispatch(level, msg, *args, **kwargs)

    def findCaller(self, stack_info=False, stacklevel=1):
        """Resolve application callers on Python 3.7+, skipping logging wrappers.

        Accept both the Python 3.7 and newer findCaller signatures. Count only
        application frames so explicit stacklevel values work on runtimes whose
        standard Logger._log supports that keyword.
        """
        frame = logging.currentframe()
        try:
            remaining = max(1, stacklevel)
            while frame is not None:
                if frame.f_globals.get("__name__") not in ("logging", __name__):
                    remaining -= 1
                    if remaining == 0:
                        break
                frame = frame.f_back
            if frame is None:
                return "(unknown file)", 0, "(unknown function)", None

            stack_text = None
            if stack_info:
                with io.StringIO() as stream:
                    stream.write("Stack (most recent call last):\n")
                    traceback.print_stack(frame, file=stream)
                    stack_text = stream.getvalue().rstrip("\n")
            return frame.f_code.co_filename, frame.f_lineno, frame.f_code.co_name, stack_text
        finally:
            # Do not retain references to application frames.
            del frame

    def _dispatch(self, level, msg, *args, **kwargs):
        security_event = kwargs.pop("security_event", False)
        if security_event:
            # Security delivery is independent of the diagnostic level.
            self._emit_security_event(level, msg, args, kwargs)
        # Always retain normal diagnostic behavior. If both paths reach the
        # same sink, the duplicate is intentional and the audit copy is tagged.
        if self.isEnabledFor(level):
            self._log(level, msg, args, **kwargs)

    def _emit_security_event(self, level, msg, args, kwargs):
        """Send a string-only security-event record, bypassing the diagnostic threshold."""
        from usrp_mpm import prefs

        # The runtime preference controls only the security sink, not the
        # ordinary diagnostic mirror performed by _dispatch().
        if not prefs.get_prefs().getboolean("mpm", "security_event_logging_enabled"):
            return
        root_logger = LOGGER
        if root_logger is None:
            return

        # Stage 1 is string-only: do not copy caller extras, exception details,
        # or stack data into the security-event record.
        message = msg % args if args else msg
        if not isinstance(message, str):
            message = str(message)
        fn, lno, func, _ = self.findCaller(False, kwargs.get("stacklevel", 1))
        record = self.makeRecord(self.name, level, fn, lno, message, (), None, func, None, None)
        # This is an independent security-event path. Duplicates with normal
        # diagnostics are intentional; the formatter labels this copy [usrp-audit].
        for handler in root_logger.security_event_handlers:
            if level < handler.level:
                continue
            try:
                handler.handle(record)
            except Exception as error:
                # Do not print the record or arbitrary exception text to stderr:
                # stderr may itself be a configured security-event destination.
                self.security_event_errors.append({"error_type": type(error).__name__})

    def get_log_buf(self):
        """
        Return the contents of the logging queue, formatted as a list of
        dictionaries.
        """
        records = []
        # Note: This loop does not guarantee that all log items will be
        # returned. The while loop is set up to be bounded, and to return as
        # soon as is sensible.
        while len(records) < self.py_log_buf.maxlen:
            try:
                records.append(self.py_log_buf.pop())
            except IndexError:
                break
        return [
            {
                "name": record.name,
                "message": record.message,
                "levelname": record.levelname,
                "msecs": int(record.msecs),
            }
            for record in records
        ]


def get_logger(child_name):
    """
    Returns a child logger. Prior to calling this, get_main_logger() needs to
    have been called.
    """
    assert LOGGER is not None
    return get_main_logger().getChild(child_name)


if __name__ == "__main__":
    print("Testing logger: ")
    LOG = get_main_logger().getChild("test")
    LOG.setLevel(TRACE)
    LOG.trace("trace message")
    LOG.debug("debug message")
    LOG.info("info message")
    LOG.warning("warning message")
    LOG.error("error message")
    LOG.critical("critical message")

    LOG2 = get_main_logger()
    LOG3 = get_main_logger()
    assert LOG2 is LOG3
