#!/usr/bin/env python3
#
# Copyright 2026 Ettus Research, a National Instruments Brand
#
# SPDX-License-Identifier: LGPL-3.0-or-later
#
"""Orchestrate MPM, Cocotb, and a UHD application for an image-core test."""

from __future__ import annotations

import argparse
import os
import queue
import shlex
import signal
import shutil
import subprocess
import sys
import threading
import time
from datetime import datetime
from pathlib import Path

READINESS_TIMEOUT_SECONDS = 120
COCOTB_STARTUP_TIMEOUT_SECONDS = 300
CLEANUP_TIMEOUT_SECONDS = 60
PROBE_TIMEOUT_SECONDS = 1200
TX_CAPTURE_TIMEOUT_SECONDS = 300
OUTPUT_POLL_INTERVAL_SECONDS = 0.1
RX_SAMPLE_RATE = 1.25e9
RX_SAMPLE_COUNT = 8000
TX_SAMPLE_RATE = 1.25e9
TX_SAMPLE_COUNT = 8000
TX_WAVE_FREQUENCY = 1e6
TX_TIMEBASE_RATE = 1.25e9
TX_START_DELAY_TICKS = 125000
END_OF_OUTPUT = object()


class LoggedProcess:
    def __init__(
        self,
        name: str,
        command: list[str],
        cwd: Path,
        log_path: Path,
        env: dict[str, str] | None = None,
    ) -> None:
        """Launch a named command in a new process session and log its output.

        Merge stderr into stdout and start a reader thread that also queues
        output lines for readiness checks. Inherit the environment if env is None.
        """
        self.name = name
        self.log = log_path.open("w", encoding="utf-8")
        self.log_lock = threading.Lock()
        self.lines: queue.Queue[object] = queue.Queue()
        self.eof = False
        self._write_log(f"$ {shlex.join(command)}\n")
        try:
            self.process = subprocess.Popen(
                command,
                cwd=cwd,
                env=env,
                stdout=subprocess.PIPE,
                stderr=subprocess.STDOUT,
                text=True,
                bufsize=1,
                start_new_session=True,
            )
        except OSError as error:
            self.log.write(f"Failed to start: {error}\n")
            self.log.flush()
            self.log.close()
            raise

        self.reader = threading.Thread(target=self._read_output, daemon=True)
        self.reader.start()

    def _read_output(self) -> None:
        """Copy subprocess output to the log, console, and queue, then mark EOF."""
        assert self.process.stdout is not None
        for line in self.process.stdout:
            self._write_log(line)
            print(f"[{self.name}] {line}", end="", flush=True)
            self.lines.put(line)
        self.lines.put(END_OF_OUTPUT)

    def _write_log(self, text: str) -> None:
        """Write and flush text under the log lock shared with the reader thread."""
        with self.log_lock:
            self.log.write(text)
            self.log.flush()

    def _process_group_exists(self) -> bool:
        """Return whether the process group created for this command still exists."""
        try:
            os.killpg(self.process.pid, 0)
        except ProcessLookupError:
            return False
        return True

    def _next_line(self, timeout: float) -> str | object | None:
        """Consume a queued line, returning None on timeout or END_OF_OUTPUT at EOF."""
        try:
            item = self.lines.get(timeout=timeout)
        except queue.Empty:
            return None
        if item is END_OF_OUTPUT:
            self.eof = True
            return END_OF_OUTPUT

        return str(item)

    def wait_for_marker(
        self,
        marker: str,
        timeout: float,
        watched_processes: tuple[tuple[str, LoggedProcess], ...] = (),
        nonzero_exit_processes: tuple[tuple[str, LoggedProcess], ...] = (),
    ) -> None:
        """Wait for an output line containing marker within timeout seconds.

        Raise on EOF before the marker, timeout, any watched process exit, or
        a nonzero exit from a process in nonzero_exit_processes.
        """
        deadline = time.monotonic() + timeout
        while True:
            for watched_name, watched in watched_processes:
                watched_code = watched.process.poll()
                if watched_code is not None:
                    raise RuntimeError(
                        f"{watched_name} exited unexpectedly with status {watched_code}"
                    )
            for watched_name, watched in nonzero_exit_processes:
                watched_code = watched.process.poll()
                if watched_code not in (None, 0):
                    raise RuntimeError(f"{watched_name} exited with status {watched_code}")

            remaining = deadline - time.monotonic()
            if remaining <= 0:
                raise TimeoutError(
                    f"{self.name} did not print {marker!r} within {timeout} seconds"
                )

            line = self._next_line(min(OUTPUT_POLL_INTERVAL_SECONDS, remaining))
            if line is END_OF_OUTPUT:
                return_code = self.process.wait()
                raise RuntimeError(
                    f"{self.name} exited with status {return_code} before printing {marker!r}"
                )
            if isinstance(line, str) and marker in line:
                return

    def wait(
        self,
        timeout: float | None,
        watched_processes: tuple[tuple[str, LoggedProcess], ...] = (),
        wait_for_group: bool = False,
    ) -> int:
        """Wait for exit and output EOF, then return the command's exit status.

        Optionally wait for all process-group members to exit too. A None
        timeout waits indefinitely; raise on timeout or a watched process exit.
        """
        deadline = None if timeout is None else time.monotonic() + timeout
        while True:
            if (
                self.process.poll() is not None
                and self.eof
                and (not wait_for_group or not self._process_group_exists())
            ):
                return self.process.wait()

            for watched_name, watched in watched_processes:
                watched_code = watched.process.poll()
                if watched_code is not None:
                    raise RuntimeError(
                        f"{watched_name} exited unexpectedly with status {watched_code}"
                    )

            if deadline is None:
                wait_time = OUTPUT_POLL_INTERVAL_SECONDS
            else:
                remaining = deadline - time.monotonic()
                if remaining <= 0:
                    raise TimeoutError(f"{self.name} did not exit within {timeout} seconds")
                wait_time = min(OUTPUT_POLL_INTERVAL_SECONDS, remaining)
            self._next_line(wait_time)

    def signal(self, sig: signal.Signals, process_group: bool = False) -> None:
        """Signal the live command or its process group, tolerating an exited target."""
        if process_group:
            try:
                os.killpg(self.process.pid, sig)
            except ProcessLookupError:
                pass
        elif self.process.poll() is None:
            self.process.send_signal(sig)

    def close(self) -> bool:
        """Stop waiting for the output reader and close the log if it has finished.

        Return False and leave the log open if the reader is still active.
        """
        self.reader.join(timeout=1)
        if self.reader.is_alive():
            self._write_log("ERROR: output reader was still active during cleanup\n")
            return False
        with self.log_lock:
            self.log.close()
        return True


class Pipeline:
    def __init__(self, testbench_dir: Path, log_dir: Path, test_name: str) -> None:
        """Initialize the selected test's paths, process registry, and failure state."""
        self.testbench_dir = testbench_dir
        self.log_dir = log_dir
        self.test_name = test_name
        self.failures: list[str] = []
        self.processes: dict[str, LoggedProcess] = {}
        self.termination_signal: int | None = None

    def start(
        self,
        name: str,
        command: list[str],
        env: dict[str, str] | None = None,
    ) -> LoggedProcess:
        """Start and register a command with a named log in the testbench directory."""
        process = LoggedProcess(
            name,
            command,
            self.testbench_dir,
            self.log_dir / f"{name}.log",
            env,
        )
        self.processes[name] = process
        return process

    def check_1mhz_tone(self, name: str, capture_file: Path) -> None:
        """Validate a capture with the tone-check script and save its output log.

        Raise RuntimeError if the checker times out or returns a nonzero status.
        """
        command = [
            sys.executable,
            str(self.testbench_dir / "check_1mhz_tone.py"),
            str(capture_file),
            "--sample-rate",
            str(TX_SAMPLE_RATE),
            "--frequency",
            str(TX_WAVE_FREQUENCY),
        ]
        try:
            result = subprocess.run(
                command,
                cwd=self.testbench_dir,
                capture_output=True,
                text=True,
                timeout=30,
                check=False,
            )
        except subprocess.TimeoutExpired as error:
            raise RuntimeError(f"{name} timed out") from error
        log_path = self.log_dir / f"{name}.log"
        log_path.write_text(
            f"$ {shlex.join(command)}\n{result.stdout}{result.stderr}",
            encoding="utf-8",
        )
        if result.stdout:
            print(result.stdout, end="", flush=True)
        if result.stderr:
            print(result.stderr, end="", file=sys.stderr, flush=True)
        if result.returncode != 0:
            raise RuntimeError(f"{name} exited with status {result.returncode}")

    def report_failure(self, message: str) -> None:
        """Record a pipeline failure and immediately report it on stderr."""
        self.failures.append(message)
        print(f"ERROR: {message}", file=sys.stderr, flush=True)

    def handle_sigterm(self, signum: int, _frame: object) -> None:
        """Record termination and raise SystemExit to run pipeline cleanup.

        Ignore further instances of this signal while cleanup is in progress.
        """
        self.termination_signal = signum
        signal.signal(signum, signal.SIG_IGN)
        raise SystemExit(128 + signum)

    def terminate(
        self,
        process: LoggedProcess,
        timeout: float = CLEANUP_TIMEOUT_SECONDS,
        process_group: bool = True,
    ) -> int | None:
        """Stop a command or group with SIGTERM, escalating to SIGKILL on timeout.

        Record cleanup failures and return the exit status, or None if the
        command or group still has not stopped after escalation.
        """
        if process_group or process.process.poll() is None:
            process._write_log(f"Sending SIGTERM (cleanup timeout: {timeout}s)\n")
            process.signal(signal.SIGTERM, process_group=process_group)
        try:
            return process.wait(timeout, wait_for_group=process_group)
        except TimeoutError:
            self.report_failure(
                f"{process.name} did not stop after SIGTERM within {timeout} seconds"
            )
            if process_group or process.process.poll() is None:
                process.signal(signal.SIGKILL, process_group=process_group)
            try:
                return process.wait(2, wait_for_group=process_group)
            except TimeoutError as error:
                self.report_failure(str(error))
                return None

    def terminate_process_groups(self) -> None:
        """Terminate all registered groups within a shared cleanup deadline.

        Send SIGTERM to every group before waiting, then escalate timed-out
        groups to SIGKILL and record any cleanup failures.
        """
        processes = list(self.processes.values())
        for process in processes:
            process._write_log("Sending SIGTERM to process group during cleanup\n")
            try:
                process.signal(signal.SIGTERM, process_group=True)
            except OSError as error:
                self.report_failure(
                    f"Could not send SIGTERM to {process.name} process group: {error}"
                )

        deadline = time.monotonic() + CLEANUP_TIMEOUT_SECONDS
        for process in processes:
            remaining = max(0.0, deadline - time.monotonic())
            try:
                process.wait(remaining, wait_for_group=True)
            except TimeoutError:
                self.report_failure(
                    f"{process.name} process group did not stop after "
                    f"SIGTERM within {CLEANUP_TIMEOUT_SECONDS} seconds"
                )
                try:
                    process.signal(signal.SIGKILL, process_group=True)
                except OSError as error:
                    self.report_failure(
                        f"Could not send SIGKILL to {process.name} process group: {error}"
                    )
                try:
                    process.wait(2, wait_for_group=True)
                except TimeoutError as error:
                    self.report_failure(str(error))

    def run(self) -> int:
        """Run MPM, Cocotb, and the selected UHD application with capture checks.

        Always clean up launched processes and logs. Return 0 on success or 1
        if startup, execution, validation, or cleanup reports a failure.
        """
        mpm: LoggedProcess | None = None
        cocotb: LoggedProcess | None = None
        probe: LoggedProcess | None = None
        shutdown: LoggedProcess | None = None
        mpm_ready = False
        cocotb_ready = False
        probe_code: int | None = None
        shutdown_code: int | None = None
        cocotb_code: int | None = None
        mpm_code: int | None = None

        try:
            mpm_env = os.environ.copy()
            mpm_env["UHD_SIM_EXTERNAL_CHDR"] = "1"
            mpm = self.start(
                "mpm",
                [
                    sys.executable,
                    str(Path(os.environ["UHD_SIM_PREFIX"]) / "bin/usrp_hwd.py"),
                    "--no-logbuf",
                    "--default-args",
                    "preset=X420",
                ],
                env=mpm_env,
            )
            mpm.wait_for_marker("RPC server ready!", READINESS_TIMEOUT_SECONDS)
            mpm_ready = True

            cocotb_env = os.environ.copy()
            cocotb_env.pop("TX_CAPTURE_FILE", None)
            cocotb_env.pop("TX_CAPTURE_SAMPLE_COUNT", None)
            if self.test_name == "tx_waveforms":
                cocotb_env["TX_CAPTURE_FILE"] = str(self.log_dir / "radio0_tx.npy")
                cocotb_env["TX_CAPTURE_SAMPLE_COUNT"] = str(TX_SAMPLE_COUNT)
            cocotb = self.start(
                "cocotb",
                [
                    "bash",
                    "-c",
                    (
                        'modelsim_args=(); '
                        'if [[ -n ${MODELSIM:-} && -d $(dirname "$MODELSIM") ]]; then '
                        'modelsim_args=(--modelsim-path "$(dirname "$MODELSIM")"); fi '
                        '&& source ../../../top/x400/setupenv.sh '
                        '--vivado-path "${XILINX_VIVADO:-}" "${modelsim_args[@]}" '
                        '&& export PATH="$(dirname "$VSIM_PATH"):$PATH" '
                        '&& WRITABLE_DIR="${BUILD_SOURCESDIRECTORY:-$PWD}" '
                        '&& if [[ -z $BUILD_SOURCESDIRECTORY ]]; then '
                        'cp --no-preserve=mode -f "$MODELSIM_INI" "$WRITABLE_DIR/modelsim.ini"; fi '
                        '&& export SIM_COMPLIBDIR="$WRITABLE_DIR" '
                        '&& export MODELSIM_INI="$WRITABLE_DIR/modelsim.ini" '
                        '&& export MODELSIM="$MODELSIM_INI" '
                        '&& echo "Using writable ModelSim ini: $MODELSIM_INI" && make'
                    ),
                ],
                env=cocotb_env,
            )
            cocotb.wait_for_marker("COCOTB_READY", COCOTB_STARTUP_TIMEOUT_SECONDS)
            cocotb_ready = True

            output_file = self.log_dir / "radio1_rx.npy"
            if self.test_name == "rx_to_file":
                rx_script = self.testbench_dir.parents[4] / "host/examples/python/rx_to_file.py"
                probe_command = [
                    sys.executable,
                    str(rx_script),
                    "--args",
                    "type=x4xx,addr=127.0.0.1",
                    "--output-file",
                    str(output_file),
                    "--freq",
                    "2.4e9",
                    "--rate",
                    str(RX_SAMPLE_RATE),
                    "--duration",
                    str(RX_SAMPLE_COUNT / RX_SAMPLE_RATE),
                    "--channels",
                    "1",
                    "--numpy",
                ]
                probe_env = os.environ.copy()
            elif self.test_name == "tx_waveforms":
                tx_script = (
                    self.testbench_dir.parents[4] / "host/examples/python/tx_waveforms.py"
                )
                probe_command = [
                    sys.executable,
                    str(tx_script),
                    "--args",
                    "type=x4xx,addr=127.0.0.1",
                    "--rate",
                    str(TX_SAMPLE_RATE),
                    "--freq",
                    "2.4e9",
                    "--duration",
                    str(TX_SAMPLE_COUNT / TX_SAMPLE_RATE),
                    "--channels",
                    "0",
                    "--waveform",
                    "sine",
                    "--wave-freq",
                    str(TX_WAVE_FREQUENCY),
                    "--tx-delay",
                    str(TX_START_DELAY_TICKS / TX_TIMEBASE_RATE),
                ]
                probe_env = os.environ.copy()
            else:
                probe_command = [
                    str(Path(os.environ["UHD_SIM_PREFIX"]) / "bin/uhd_usrp_probe"),
                    "--args",
                    "type=x4xx,addr=127.0.0.1",
                ]
                probe_env = os.environ.copy()
            probe_env.setdefault("UHD_TIMEOUT_MULTIPLIER", "100")
            probe = self.start(
                self.test_name,
                probe_command,
                env=probe_env,
            )
            if self.test_name == "tx_waveforms":
                cocotb.wait_for_marker(
                    "TX_CAPTURE_COMPLETE",
                    TX_CAPTURE_TIMEOUT_SECONDS,
                    watched_processes=(("MPM simulator", mpm),),
                    nonzero_exit_processes=((self.test_name, probe),),
                )
                shutdown = self.start(
                    "shutdown",
                    [
                        sys.executable,
                        str(self.testbench_dir / "shutdown_testbench.py"),
                        "--timeout",
                        str(CLEANUP_TIMEOUT_SECONDS),
                    ],
                )
                shutdown_code = shutdown.wait(CLEANUP_TIMEOUT_SECONDS)
                if shutdown_code != 0:
                    raise RuntimeError(
                        f"shutdown_testbench.py exited with status {shutdown_code}"
                    )
                cocotb_code = cocotb.wait(
                    CLEANUP_TIMEOUT_SECONDS,
                    watched_processes=(("MPM simulator", mpm),),
                )
                if cocotb_code != 0:
                    raise RuntimeError(
                        f"Cocotb simulation exited with status {cocotb_code}"
                    )
                probe_code = probe.wait(
                    TX_CAPTURE_TIMEOUT_SECONDS,
                    watched_processes=(("MPM simulator", mpm),),
                )
            else:
                probe_code = probe.wait(
                    PROBE_TIMEOUT_SECONDS,
                    watched_processes=(
                        ("MPM simulator", mpm),
                        ("Cocotb simulation", cocotb),
                    ),
                )

            if self.test_name == "rx_to_file" and probe_code == 0:
                import numpy as np

                samples = np.load(output_file, allow_pickle=False)
                if samples.size != RX_SAMPLE_COUNT:
                    raise RuntimeError(
                        f"Expected {RX_SAMPLE_COUNT} RX samples, got {samples.size}"
                    )
                print(f"Saved {samples.size} radio1 RX samples to {output_file}")
                self.check_1mhz_tone("rx_tone_check", output_file)
            elif self.test_name == "tx_waveforms" and probe_code == 0:
                self.check_1mhz_tone(
                    "tx_tone_check", self.log_dir / "radio0_tx.npy"
                )
        except (OSError, RuntimeError, TimeoutError) as error:
            self.report_failure(str(error))
        finally:
            if self.termination_signal is not None:
                self.terminate_process_groups()

            if probe is not None:
                probe_code = self.terminate(probe, process_group=True)

            if cocotb is not None and cocotb.process.poll() is None:
                if cocotb_ready:
                    if shutdown is None:
                        shutdown_command = [
                            sys.executable,
                            str(self.testbench_dir / "shutdown_testbench.py"),
                            "--timeout",
                            str(CLEANUP_TIMEOUT_SECONDS),
                        ]
                        try:
                            shutdown = self.start("shutdown", shutdown_command)
                        except (OSError, RuntimeError) as error:
                            self.report_failure(str(error))
                    if shutdown is not None and shutdown.process.poll() is None:
                        try:
                            shutdown_code = shutdown.wait(CLEANUP_TIMEOUT_SECONDS)
                        except (RuntimeError, TimeoutError) as error:
                            self.report_failure(str(error))
                    if shutdown is not None and shutdown.process.poll() is not None:
                        shutdown_code = shutdown.process.returncode
                    if shutdown_code not in (None, 0):
                        self.report_failure(
                            f"shutdown_testbench.py exited with status {shutdown_code}"
                        )
                else:
                    self.report_failure(
                        "Cocotb did not become ready; terminating its process group"
                    )

                if cocotb.process.poll() is None:
                    try:
                        cocotb_code = cocotb.wait(CLEANUP_TIMEOUT_SECONDS)
                    except TimeoutError as error:
                        self.report_failure(str(error))
                        cocotb_code = self.terminate(cocotb, process_group=True)
                else:
                    cocotb_code = cocotb.process.returncode

            if cocotb is not None:
                cocotb_code = self.terminate(cocotb, process_group=True)

            if mpm is not None:
                mpm_code = self.terminate(mpm, process_group=True)

            if shutdown is not None:
                shutdown_code = self.terminate(shutdown, process_group=True)

            for process in self.processes.values():
                if not process.close():
                    self.report_failure(
                        f"{process.name} output stream did not close during cleanup"
                    )

            if self.test_name == "tx_waveforms" and probe_code == 0 and cocotb_code == 0:
                tx_capture_file = self.log_dir / "radio0_tx.npy"
                try:
                    import numpy as np

                    tx_samples = np.load(tx_capture_file, allow_pickle=False)
                except (OSError, ValueError) as error:
                    self.report_failure(f"Could not load Radio 0 TX capture: {error}")
                else:
                    if tx_samples.size == 0:
                        self.report_failure("Radio 0 TX capture contains no samples")
                    else:
                        print(
                            f"Saved {tx_samples.size} Radio 0 TX samples to {tx_capture_file}"
                        )

            return_codes = {
                "MPM simulator": mpm_code,
                "Cocotb simulation": cocotb_code,
                self.test_name: probe_code,
                "shutdown_testbench.py": shutdown_code,
            }
        for name, return_code in return_codes.items():
            if return_code is not None and return_code != 0:
                self.report_failure(f"{name} exited with status {return_code}")

        if not mpm_ready:
            self.report_failure("MPM simulator did not become ready")
        if not cocotb_ready:
            self.report_failure("Cocotb simulation did not become ready")
        if any(return_code not in (None, 0) for return_code in return_codes.values()):
            self.report_failure("Not all pipeline subprocesses completed successfully")

        if self.failures:
            print(f"Pipeline failed. Logs: {self.log_dir}", file=sys.stderr)
            return 1

        print(f"Pipeline completed successfully. Logs: {self.log_dir}")
        return 0


def main() -> int:
    """Parse the test CLI, back up existing logs, and run the selected pipeline.

    Install SIGTERM handling and return the pipeline's status, or 1 if log
    directory preparation fails.
    """
    parser = argparse.ArgumentParser(
        description="Run an X420 MPM/Cocotb RX, TX, or device-probe test"
    )
    parser.add_argument(
        "--test",
        choices=("tx_waveforms", "rx_to_file", "uhd_usrp_probe"),
        default="tx_waveforms",
        help="application to run (default: tx_waveforms)",
    )
    parser.add_argument(
        "--log-dir",
        type=Path,
        help="directory for per-process logs (default: orchestration_logs beside this script)",
    )
    args = parser.parse_args()

    testbench_dir = Path(__file__).resolve().parent
    log_dir = args.log_dir or (testbench_dir / "orchestration_logs")
    log_dir = log_dir.expanduser().resolve()
    try:
        log_dir.mkdir(parents=True, exist_ok=True)
    except OSError as error:
        print(f"ERROR: could not create log directory {log_dir}: {error}", file=sys.stderr)
        return 1

    previous_logs = [path for path in log_dir.glob("*.log") if path.is_file()]
    if previous_logs:
        timestamp = datetime.now().astimezone().strftime("%Y%m%dT%H%M%S.%f%z")
        backup_dir = log_dir / "backups" / timestamp
        try:
            backup_dir.mkdir(parents=True, exist_ok=False)
            for path in previous_logs:
                shutil.copy2(path, backup_dir / path.name)
        except OSError as error:
            print(f"ERROR: could not back up existing logs: {error}", file=sys.stderr)
            return 1
        print(f"Backed up existing logs to {backup_dir}")

    pipeline = Pipeline(testbench_dir, log_dir, args.test)
    signal.signal(signal.SIGTERM, pipeline.handle_sigterm)
    return pipeline.run()


if __name__ == "__main__":
    raise SystemExit(main())
