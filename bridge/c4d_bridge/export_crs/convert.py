# SPDX-License-Identifier: GPL-3.0-or-later
"""File > Export > "Cinema 4D (.c4d)" without Blender (0.4.0, R3): a Cycles Render Scene handed to a Cinema 4D on
this machine, which turns it into a .c4d file and ends.

The plugin's side is a command line, its exit codes and a result file, defined in protocol/protocol.md, "A Cycles
Render Scene file", paragraph "Converting without a window". That paragraph is all this module knows of Cinema 4D:
the program is started with the documented arguments and an environment without `OCIO`, its exit code is read
against the documented table, and the result file is read and deleted. Nothing here reads or writes a .c4d file.

Plain Python (no bpy), so that it runs and is tested without Blender. The add-on (bridge/__init__.py) writes the
.crs with export_crs.export where a Job says, then lets the Job start Cinema 4D, wait or poll, and finish:

    job = Job("C:/shots/shot.c4d", "C:/Program Files/Maxon Cinema 4D 2027/Commandline.exe")
    result = export_crs.export(job.crs, context)
    job.exported(result.files)
    job.start()
    outcome = job.wait()          # or job.poll() from a timer, and job.cancel()

Where the Cycles Render Scene goes ("Keep the Cycles Render Scene"):
- kept: beside the .c4d as <name>.crs, with its folder <name>_files when it wrote one; both stay.
- not kept: into a new temporary folder, removed after the conversion, so that nothing but the .c4d is left. But a
  .c4d names the files of a .crs's folder by their paths, and the pictures Blender holds only in memory (or every
  picture with "Copy Files") are written into that folder: so when the export wrote files, the folder is moved
  beside the .c4d as <name>_files (and stays), the .crs beside it under a name of its own for the conversion, and
  only the .crs is deleted after.
Cinema 4D writes a .c4d of a name of its own beside the target, which replaces the target only when the conversion
succeeded: a cancel, a timeout or a failure leaves an existing file of the target's name as it was and nothing new.
"""

import json
import os
import shutil
import subprocess
import tempfile
import time
import uuid

# The environment variable with extra arguments for Cinema 4D, separated by "|", put before -cyclesrender-convert
# (for tests: a preferences folder of their own, `g_prefsPath=...`). A person's export uses none.
ARGUMENTS_VARIABLE = "CYCLES_RENDER_C4D_ARGUMENTS"

# How long a conversion may take before Cinema 4D is ended (a start takes 5 to 9 seconds).
DEFAULT_TIMEOUT = 600.0

# The exit codes of protocol.md, "Converting without a window", each with a sentence for the user.
EXIT_CODES = {
    30: "Cinema 4D was not given the two files to convert (exit code 30). This is a fault of the export: please report it.",
    31: "Cinema 4D could not open the Cycles Render Scene it was given (exit code 31).",
    32: "Cinema 4D could not read the Cycles Render Scene: the file is not one, or it is cut short (exit code 32).",
    33: "The Cycles Render plugin in that Cinema 4D is older than this extension and cannot read the scene "
        "(exit code 33). Update the plugin there.",
    34: "The Cycles Render plugin could not build the Cinema 4D document (exit code 34).",
    35: "The document was built, but Cinema 4D could not save the .c4d file (exit code 35). Can the folder be "
        "written, and is the file open in another program?",
}

# Exit code 0 without a result file, and any code not in the table: Cinema 4D's own.
NOT_RUN = ("The Cycles Render plugin did not run in that Cinema 4D (exit code {code}): is it installed there? Check "
           "the Cinema 4D path and the Plugin Folder in the add-on's Preferences, and that this Cinema 4D starts "
           "and has a licence.")


def extra_arguments(environ=None):
    """The arguments of CYCLES_RENDER_C4D_ARGUMENTS, in order, without empty ones."""
    text = (os.environ if environ is None else environ).get(ARGUMENTS_VARIABLE, "")
    return [part.strip() for part in text.split("|") if part.strip()]


def child_environment(environ=None):
    """The environment Cinema 4D is started with: this process's, without `OCIO` (a Cinema 4D that finds it takes
    that colour configuration instead of its own, and Blender 5.1 to 5.3 set it for themselves).

    Built from Python's os.environ and always passed explicitly: Blender 5.1 sets `OCIO` in the process's
    environment below os.environ, so a child started without an explicit environment would inherit it."""
    source = os.environ if environ is None else environ
    return {name: value for name, value in source.items() if name.upper() != "OCIO"}


def command(program, crs_path, output_path, plugin_folder="", extra=()):
    """The documented command line: the program, g_allowParallelInstance=true, the plugin folder when one is set,
    the extra arguments, -cyclesrender-convert and the two paths."""
    arguments = [program, "g_allowParallelInstance=true"]
    if plugin_folder:
        arguments.append(f"g_additionalModulePath={plugin_folder}")
    return arguments + list(extra) + ["-cyclesrender-convert", crs_path, output_path]


def result_path(output_path):
    """The result file the plugin writes beside the output."""
    return output_path + ".result.json"


def read_result(output_path):
    """The result file of a conversion to `output_path` as a dict, or None when there is none or it cannot be read.
    The file is deleted (the reader's part, by the protocol)."""
    path = result_path(output_path)
    if not os.path.isfile(path):
        return None
    try:
        with open(path, encoding="utf-8") as handle:
            result = json.load(handle)
    except (OSError, ValueError):
        result = None
    _remove(path)
    return result if isinstance(result, dict) else None


def describe_built(built):
    """The result's `built` ([[what, count], ...]) as words: "12 polygon objects, 3 lights"."""
    parts = []
    for entry in built or ():
        if isinstance(entry, (list, tuple)) and len(entry) == 2:
            parts.append(f"{entry[1]} {entry[0]}")
    return ", ".join(parts)


def _size(path):
    size = os.path.getsize(path)
    return f"{size / 1048576:.1f} MB" if size >= 1048576 else f"{max(1, size // 1024)} KB"


def _remove(path):
    try:
        os.remove(path)
    except OSError:
        pass


class Outcome:
    """How a conversion ended: `ok`, `code` (the exit code, None when Cinema 4D never ended by itself), `message`
    (one sentence for Blender's Info or Error line), `left_out` (the plugin's sentences), `result` (the result file
    or None), `seconds`, `log` (the last lines Cinema 4D printed, for the console when it failed)."""

    def __init__(self, ok, code, message, result=None, seconds=0.0, log=()):
        self.ok, self.code, self.message, self.result, self.seconds = ok, code, message, result, seconds
        self.left_out = [str(s) for s in (result or {}).get("left_out", []) or []] if ok else []
        self.log = list(log)


class Job:
    """One export to a .c4d file at `output`: where the Cycles Render Scene is written (`crs`), the conversion by
    `program` (a Cinema 4D's Commandline.exe), and what is left after it (see this module's docstring)."""

    def __init__(self, output, program, plugin_folder="", keep_crs=False, timeout=DEFAULT_TIMEOUT, environ=None):
        self.output = os.path.abspath(output)
        self.folder = os.path.dirname(self.output)
        self.stem = os.path.splitext(os.path.basename(self.output))[0]
        self.program, self.plugin_folder, self.keep_crs = program, plugin_folder, keep_crs
        self.timeout = timeout
        self.environ = os.environ if environ is None else environ
        token = uuid.uuid4().hex[:8]
        # What Cinema 4D writes; it replaces `output` only after a conversion that succeeded.
        self.converting = os.path.join(self.folder, f"{self.stem}.converting-{token}.c4d")
        self._token = token
        self._temporary = None if keep_crs else tempfile.mkdtemp(prefix="cycles_render_c4d_")
        self.crs = os.path.join(self.folder if keep_crs else self._temporary, self.stem + ".crs")
        self._moved, self._made_files_folder = [], False
        self.process, self.started, self.timed_out, self.cancelled = None, None, False, False
        self._log = None
        self.arguments = []

    # --- before Cinema 4D starts --------------------------------------------------------------------------------
    def exported(self, files):
        """Called after the .crs was written at `crs`, with the export's `files` (written beside it). Not kept and
        with files: the folder goes beside the .c4d as <name>_files and the .crs beside it for the conversion."""
        if self._temporary is None or not files:
            return
        source = os.path.join(self._temporary, self.stem + "_files")
        target = os.path.join(self.folder, self.stem + "_files")
        self._made_files_folder = not os.path.isdir(target)
        os.makedirs(target, exist_ok=True)
        for path in files:
            destination = os.path.join(target, os.path.relpath(path, source))
            os.makedirs(os.path.dirname(destination), exist_ok=True)
            if os.path.isfile(destination):
                os.remove(destination)
            shutil.move(path, destination)
            self._moved.append(destination)
        beside = os.path.join(self.folder, f"{self.stem}.converting-{self._token}.crs")
        shutil.move(self.crs, beside)
        self.crs = beside

    def start(self):
        """Start Cinema 4D without a window and without `OCIO`. Raises OSError when the program cannot be started
        (the Job is cleaned up then)."""
        self.arguments = command(self.program, self.crs, self.converting, self.plugin_folder, extra_arguments(self.environ))
        handle, log_path = tempfile.mkstemp(prefix="cycles_render_c4d_", suffix=".log")
        self._log = log_path
        try:
            with os.fdopen(handle, "wb") as log:
                self.process = subprocess.Popen(self.arguments, env=child_environment(self.environ), stdin=subprocess.DEVNULL,
                                                stdout=log, stderr=subprocess.STDOUT,
                                                creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        except OSError:
            self.discard()
            raise
        self.started = time.monotonic()

    # --- while it runs --------------------------------------------------------------------------------------------
    def elapsed(self):
        return 0.0 if self.started is None else time.monotonic() - self.started

    def pid(self):
        return None if self.process is None else self.process.pid

    def poll(self):
        """The exit code once Cinema 4D has ended, else None. Past the timeout it is ended."""
        code = self.process.poll()
        if code is None and self.elapsed() > self.timeout:
            self.timed_out = True
            self._end()
            code = self.process.returncode
        return code

    def wait(self, step=0.1):
        """Wait for the end (or the timeout), then finish: the Outcome."""
        while self.poll() is None:
            time.sleep(step)
        return self.finish()

    def cancel(self):
        """End Cinema 4D (this process, by its own handle) and clean up: the Outcome of a cancel."""
        self.cancelled = True
        self._end()
        return self.finish()

    def _end(self):
        if self.process is not None and self.process.poll() is None:
            self.process.kill()          # TerminateProcess on the handle of the process this Job started
            try:
                self.process.wait(10)
            except subprocess.TimeoutExpired:
                pass

    # --- after it ended ---------------------------------------------------------------------------------------------
    def finish(self):
        """Read the exit code and the result file, put the .c4d in place or leave nothing, clean up: an Outcome."""
        code = self.process.returncode
        result = read_result(self.converting)
        seconds = self.elapsed()
        if self.cancelled:
            outcome = Outcome(False, None, "The export to Cinema 4D was cancelled: no .c4d file was written.", result, seconds)
        elif self.timed_out:
            outcome = Outcome(False, None, f"Cinema 4D did not finish within {self.timeout:g} seconds and was ended: no "
                                           ".c4d file was written.", result, seconds)
        elif code == 0 and result is not None and result.get("ok") and os.path.isfile(self.converting):
            try:
                os.replace(self.converting, self.output)
            except OSError as error:
                outcome = Outcome(False, code, f"Cinema 4D converted the scene, but {os.path.basename(self.output)} could "
                                               f"not be replaced: {error}", result, seconds)
            else:
                built = describe_built(result.get("built"))
                outcome = Outcome(True, 0, f"Cinema 4D file written: {os.path.basename(self.output)} "
                                           f"({_size(self.output)}, {seconds:.1f} s)" + (f": {built}." if built else "."),
                                  result, seconds)
        else:
            message = EXIT_CODES[code] if code in EXIT_CODES else NOT_RUN.format(code=code)
            said = str((result or {}).get("message") or "").strip()
            if said:
                message += f" Cinema 4D said: {said}"
            outcome = Outcome(False, code, message, result, seconds)
        if not outcome.ok:
            outcome.log = self._log_tail()
        self._clean(outcome.ok)
        return outcome

    def discard(self):
        """Clean up after an export that never reached Cinema 4D (or could not start it)."""
        self._clean(False)

    def _log_tail(self, lines=20):
        if not self._log or not os.path.isfile(self._log):
            return []
        try:
            with open(self._log, encoding="utf-8", errors="replace") as handle:
                return [line.rstrip() for line in handle.read().splitlines() if line.strip()][-lines:]
        except OSError:
            return []

    def _clean(self, ok):
        _remove(self.converting)
        _remove(result_path(self.converting))
        if self._log:
            _remove(self._log)
            self._log = None
        if self._temporary is not None:
            if self.crs != os.path.join(self._temporary, self.stem + ".crs"):
                _remove(self.crs)                        # the .crs put beside the .c4d for the conversion
            shutil.rmtree(self._temporary, ignore_errors=True)
            if not ok:
                for path in self._moved:                 # nothing names them: no .c4d was written
                    _remove(path)
                if self._made_files_folder:
                    shutil.rmtree(os.path.join(self.folder, self.stem + "_files"), ignore_errors=True)
            self._temporary = None
