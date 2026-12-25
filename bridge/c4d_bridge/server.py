# SPDX-License-Identifier: GPL-3.0-or-later
"""The bridge server: one socket thread, one queue, and all bpy work on Blender's main thread.

The socket thread only moves bytes into the queue. Requests are handled on the main thread:
in a background Blender by a blocking loop (there is no event loop to hook into), in a
windowed Blender by a timer on Blender's own loop so the viewport keeps rendering.
"""

import json
import os
import queue
import socket
import threading
import traceback

import bpy

from . import BRIDGE_VERSION, final, protocol
from .errors import RequestError
from .render import devices, settings
from .scene import Scene, cameras, compositor, environments, lines, osl, sequences, trace_sets

CONNECT_TIMEOUT_SECONDS = 60.0

EXIT_OK = 0
EXIT_CONNECTION_LOST = 2
EXIT_NO_CLIENT = 3


class Bridge:
    """One bridge per Blender: the listening socket, the one client, and the request handlers.

    To add an operation, write a method that returns (reply fields, reply blobs), or raises
    RequestError to answer with an error, and enter it in self.handlers. Describe it in
    protocol/protocol.md in the same change.
    """

    def __init__(self, handshake_path, token):
        self.handshake_path = handshake_path
        self.token = token
        self.mode = "final" if bpy.app.background else "viewport"
        self.inbox = queue.Queue()
        self.sock = None
        self.send_lock = threading.Lock()
        self.authenticated = False
        self.exit_code = None  # set when the bridge should quit
        self.scene = Scene()
        self.handlers = {
            "hello": self.handle_hello,
            "ping": self.handle_ping,
            "shutdown": self.handle_shutdown,
            "scene": self.handle_scene,
            "settings": self.handle_settings,
            "get": self.handle_get,
            "blend_info": self.handle_blend_info,
            "blend_effects": self.handle_blend_effects,
            "osl_info": lambda header, blobs: osl.info(header),
            "movie_info": lambda header, blobs: (sequences.movie_info(header), ()),
            "render": self.handle_render,
            "material_preview": self.handle_material_preview,
            "save_blend": self.handle_save_blend,
            "view_start": lambda header, blobs: (self._resized(self._viewport().start(int(header["width"]), int(header["height"]))), ()),
            "view_stop": lambda header, blobs: (self._viewport().stop(), ()),
            "view_pause": lambda header, blobs: (self._viewport().pause(header.get("paused", True)), ()),
            "view_size": lambda header, blobs: (self._resized(self._viewport().resize(int(header["width"]), int(header["height"]))), ()),
            "view_pass": lambda header, blobs: (self._viewport().set_pass(header["pass"]), ()),
            "view_camera": self.handle_view_camera,
            "view_region": lambda header, blobs: (self._viewport().set_region(header.get("region")), ()),
            "view_window": lambda header, blobs: (self._viewport().show_window(header.get("visible", True)), ()),
            "view_test_pattern": lambda header, blobs: (
                self._viewport().test_pattern(int(header["width"]), int(header["height"])), ()),
        }
        self.viewport = None  # the live viewport driver; only in a windowed Blender
        self.live_block = None  # the frame block of a final render shown while it renders (final/live.py)

    # --- socket thread --------------------------------------------------------

    def listen(self):
        """Open the listening socket and publish the port in the handshake file."""
        self.listener = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self.listener.bind(("127.0.0.1", 0))
        self.listener.listen(1)
        self.listener.settimeout(CONNECT_TIMEOUT_SECONDS)
        write_handshake(self.handshake_path, {
            "protocol": protocol.VERSION,
            "port": self.listener.getsockname()[1],
            "pid": os.getpid(),
            "blender": bpy.app.version_string,
            "blender_version": list(bpy.app.version),
            "mode": self.mode,
            "bridge": BRIDGE_VERSION,
        })
        threading.Thread(target=self._socket_thread, name="c4d-bridge-socket", daemon=True).start()

    def _socket_thread(self):
        """Never touches bpy: accepts the one client and queues what it sends."""
        try:
            self.sock, _address = self.listener.accept()
        except OSError:
            self.inbox.put(("closed", EXIT_NO_CLIENT))
            return
        finally:
            self.listener.close()
        self.sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        try:
            while True:
                self.inbox.put(("message", protocol.receive_message(self.sock)))
        except (protocol.ConnectionClosed, protocol.ProtocolError, OSError):
            self.inbox.put(("closed", EXIT_CONNECTION_LOST))

    def send(self, header, blobs=()):
        """Send one message to the client (any thread)."""
        with self.send_lock:
            protocol.send_message(self.sock, header, blobs)

    # --- main thread ----------------------------------------------------------

    def process(self, item):
        """Handle one queue item on the main thread."""
        kind, payload = item
        if kind == "closed":
            if self.exit_code is None:
                self.exit_code = payload
            return
        header, blobs = payload
        request_id = header.get("id")
        try:
            op = header.get("op")
            if not self.authenticated and op != "hello":
                raise RequestError("not_authenticated", "send hello first")
            handler = self.handlers.get(op)
            if handler is None:
                raise RequestError("unknown_op", f"unknown operation {op!r}")
            fields, reply_blobs = handler(header, blobs)
            self.send({"op": "reply", "id": request_id, "ok": True, **fields}, reply_blobs)
        except RequestError as error:
            self._send_error(request_id, error.code, str(error))
            if error.code == "bad_token":
                # Close only the sending side, so the client still receives the error reply.
                # The bridge quits when the client then closes the connection.
                self.sock.shutdown(socket.SHUT_WR)
        except Exception:
            self._send_error(request_id, "internal", traceback.format_exc())

    def _send_error(self, request_id, code, message):
        try:
            self.send({"op": "reply", "id": request_id, "ok": False, "error": {"code": code, "message": message}})
        except OSError:
            pass

    def run_blocking(self):
        """Background Blender: serve until told to quit. Returns the exit code."""
        while self.exit_code is None:
            self.process(self.inbox.get())
        return self.exit_code

    def run_on_timer(self, show_window=False):
        """Windowed Blender: prepare the viewport, then serve from Blender's own loop."""
        from .viewport import Viewport

        self.viewport = Viewport(self.token)
        # Line Art follows the viewport's view, and waits for the rest where it is expensive (scene/lines.py).
        lines.set_live(self._scene_changed)

        def setup_begin():
            self.viewport.setup_begin()
            # The screen is swapped by the step above; the rest must run in a later loop pass.
            bpy.app.timers.register(setup_finish, first_interval=0.1, persistent=True)

        def setup_finish():
            self.viewport.setup_finish(show_window)
            bpy.app.timers.register(tick, first_interval=0.0, persistent=True)

        def tick():
            while self.exit_code is None:
                try:
                    self.process(self.inbox.get_nowait())
                except queue.Empty:
                    return 0.001
            if self.exit_code == EXIT_OK:
                bpy.ops.wm.quit_blender()
            else:
                os._exit(self.exit_code)  # nothing worth saving; report why Blender is going away
            return None

        bpy.app.timers.register(setup_begin, first_interval=0.0, persistent=True)

    def _viewport(self):
        """The viewport driver, or a RequestError when this Blender has none (yet)."""
        if self.viewport is None or not self.viewport.ready:
            raise RequestError("bad_request", "this operation needs a windowed Blender (viewport mode)")
        return self.viewport

    def _resized(self, reply):
        """The picture got another size: a width of Line Art in pixels is one of the picture (scene/lines.py)."""
        lines.resized(self.scene)
        return reply

    def _scene_changed(self):
        """A request changed the scene: the live render restarts its clock and its sample count."""
        if self.viewport is not None and self.viewport.ready:
            self.viewport.touch()

    # --- handlers: return (reply fields, reply blobs) -------------------------
    # Each answers the operation of its name; what it takes and answers is in protocol/protocol.md.

    def handle_hello(self, header, blobs):
        if header.get("protocol") != protocol.VERSION:
            raise RequestError("bad_request", f"this bridge speaks protocol {protocol.VERSION}")
        if header.get("token") != self.token:
            raise RequestError("bad_token", "wrong token")
        self.authenticated = True
        return {
            "protocol": protocol.VERSION,
            "blender": bpy.app.version_string,
            "blender_version": list(bpy.app.version),
            "mode": self.mode,
            "bridge": BRIDGE_VERSION,
            "cycles_devices": devices.cycles_devices(),
        }, ()

    def handle_ping(self, header, blobs):
        fields = {key: value for key, value in header.items() if key not in ("op", "id")}
        return fields, blobs

    def handle_shutdown(self, header, blobs):
        self.exit_code = EXIT_OK
        return {}, ()

    def handle_scene(self, header, blobs):
        if self.viewport is not None:
            lines.before_request(self.scene, header)
        viewport = self.viewport if self.viewport is not None and self.viewport.ready else None
        applied = []

        def apply():
            applied.append(self.scene.apply(header, blobs))
            if viewport is not None:
                viewport.set_compositor(compositor.active(self.scene))

        # A request that changes the compositor alone changes the picture, not what is rendered: Cycles
        # keeps its samples, whether values were set or a tree was built, attached or removed.
        kept = False
        if viewport is not None and compositor.is_alone(self.scene, header):
            kept = viewport.picture_only(apply, lambda: compositor.own_data(self.scene))
        else:
            apply()
        count, warnings = applied[0]
        action = self.scene.compositor_action
        reply = {"count": count, "warnings": warnings, "libraries": len(bpy.data.libraries),
                 "node_groups": len(bpy.data.node_groups)}
        if action:
            reply["compositor"] = action
        if self.scene.osl_trees:
            reply["osl_compiled"] = osl.compiled_count
        reply.update(self.scene.osl_reply or {})
        if self.scene.environments:
            reply["environments"] = environments.counts(self.scene)
        if self.scene.splat_results:
            reply["splats"] = self.scene.splat_results
        if viewport is not None:
            if kept or (action == "updated" and count == 1 and not header.get("clear") and not header.get("remove")):
                # Cycles was not told, or (Eevee) only values of the compositor changed: the picture is
                # drawn again, which publishes it; the progress is left alone.
                viewport.redraw()
                return reply, ()
            if action in ("built", "removed"):
                # Eevee: another tree does not always start the render over, and Eevee's samples are
                # counted by its redraws: make it start over, so that the progress is the new picture's.
                bpy.context.scene.update_tag()
        self._scene_changed()
        return reply, ()

    def handle_blend_info(self, header, blobs):
        from .scene import proxies
        return proxies.info(self.scene, header)

    def handle_blend_effects(self, header, blobs):
        from .scene import blend_effects
        return blend_effects.info(header)

    def handle_settings(self, header, blobs):
        working_space = bpy.data.colorspace.working_space
        reply = settings.apply(header)
        if bpy.data.colorspace.working_space != working_space:
            # Blender converts the colours of linked files when it links them, not when the space changes.
            from .scene import proxies
            proxies.relink_all(self.scene)
            compositor.after_working_space(self.scene)
        osl.after_settings(self.scene, header, reply[0]["warnings"])
        # A custom (OSL) camera, or what stands in for it, as the device now allows (scene/cameras.py).
        cameras.after_settings(self.scene, header, reply[0]["warnings"])
        # Which way trace sets work hangs on the device and on the camera chosen just now (scene/trace_sets.py).
        trace_sets.after_settings(self.scene, header, reply[0]["warnings"])
        osl.tell(self.scene, reply[0]["warnings"])
        reply[0].update(self.scene.osl_reply or {})
        # The passes the compositor's tree reads stay on whatever the settings say (scene/compositor.py).
        compositor.after_settings(self.scene)
        # A property set from Python notifies nobody; the tag makes a live viewport pick it up.
        bpy.context.scene.update_tag()
        self._scene_changed()
        return reply

    def handle_get(self, header, blobs):
        return settings.read(header)

    def handle_view_camera(self, header, blobs):
        reply = self._viewport().set_view(header)
        # Line Art that follows the render's camera follows the viewport's own view too (scene/lines.py).
        lines.follow_view(self.scene, None if header.get("camera") else header)
        return reply, ()

    def handle_render(self, header, blobs):
        # A width of Line Art in pixels is one of the picture the render makes.
        lines.update_widths(self.scene, int(header["width"]))
        problem = None
        if header.get("live") and self.viewport is None and self.live_block is None:
            try:
                self.live_block = final.live.make_block(self.token)
            except OSError as error:
                problem = f"The picture is not shown while it renders: {error}"
        reply, reply_blobs = final.render(header, self.live_block if header.get("live") else None, self.scene)
        if problem:
            reply["warnings"].append(problem)
        return reply, reply_blobs

    def handle_save_blend(self, header, blobs):
        from . import export
        window = self.viewport.window if self.viewport is not None and self.viewport.ready else None
        return export.save(self.scene, header, window)

    def handle_material_preview(self, header, blobs):
        from .final import preview
        return preview.render(self.scene, header)


def write_handshake(path, content):
    """Write the handshake file so that a reader never sees it half-written."""
    temporary = path + ".tmp"
    with open(temporary, "w", encoding="utf-8") as handle:
        json.dump(content, handle)
    os.replace(temporary, path)
