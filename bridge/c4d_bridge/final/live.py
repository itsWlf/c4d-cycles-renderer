# SPDX-License-Identifier: GPL-3.0-or-later
"""The picture of a final Cycles render while it renders, in a background Blender too.

Cycles hands its unfinished picture to Blender from time to time: to a display when there is a
window, or into the render result, which it does for previews only. In a background Blender it does
neither, because it was told at Blender's start that nobody looks ("headless"). While a Live is
entered, Cycles is told otherwise and the render counts as a preview for the time Cycles samples,
which is after it has read the scene and its settings: so it writes the unfinished picture into the
render result, and nothing else changes. The finished picture is the same to the bit
(docs/reference/blender.md, "A final render's picture while it renders").

Blender calls the `render_stats` handlers during the render, on Cycles' thread; the handler here
copies the picture into the shared-memory frame block (viewport/frame_block.py). What it shows is
the picture as the engine makes it: before denoising, the compositor and Freestyle.

Eevee keeps its final picture to itself until it is done: there is nothing to show for it.
"""

import os
import re
import time

import bpy
import numpy as np

from ..viewport.frame_block import DONE, RENDERING, FrameBlock

# At most one picture in this many seconds. Cycles writes one after a tenth of a second at first and then ever less often.
PUBLISH_SECONDS = 0.1
_SAMPLE = re.compile(r"Sample (\d+)/(\d+)")


def _tell_cycles(headless):
    """What Cycles' own start-up does (cycles/engine.py, init), with another word on whether anybody looks."""
    import _cycles
    import cycles
    user_path = os.path.dirname(os.path.abspath(bpy.utils.user_resource('CONFIG', path='')))
    _cycles.init(os.path.dirname(cycles.__file__), user_path, headless)


class Live:
    """`with Live(block, scene):` around bpy.ops.render.render(). Never fails the render: what goes
    wrong here ends the live picture and is kept in `problem`."""

    def __init__(self, block, scene):
        self.block = block
        render = scene.render
        self.size = (render.resolution_x, render.resolution_y)
        # Where a region's picture lies in the frame, from the lower left corner.
        self.corner = (int(round(render.border_min_x * self.size[0])), int(round(render.border_min_y * self.size[1]))) if render.use_border else (0, 0)
        self.engine = None      # the engine object while Cycles renders
        self.last = 0.0
        self.shown = None       # a few values of the picture published last
        self.problem = None

    def __enter__(self):
        import cycles
        self._class = cycles.CyclesRender
        self._render = self._class.render
        live = self

        def render(engine, depsgraph):
            # From here on the scene is read; only what Cycles does with its unfinished picture asks for this.
            engine.is_preview = True
            live.engine = engine
            try:
                live._render(engine, depsgraph)
            finally:
                live.engine = None
                engine.is_preview = False

        self.block.set_times(time.time(), 0.0)
        self.block.set_progress(RENDERING, 0, 0, "")
        try:
            _tell_cycles(headless=False)
            self._class.render = render
            bpy.app.handlers.render_stats.append(self._stats)
        except Exception as error:
            self.problem = str(error)
        return self

    def __exit__(self, *_exception):
        self._class.render = self._render
        if self._stats in bpy.app.handlers.render_stats:
            bpy.app.handlers.render_stats.remove(self._stats)
        try:
            _tell_cycles(headless=bpy.app.background)
        except Exception as error:
            self.problem = self.problem or str(error)
        self.block.set_progress(DONE, 0, 0, "")
        return False

    def _stats(self, *arguments):
        """Blender has news of the render: publish the picture if it is another one."""
        engine = self.engine
        now = time.perf_counter()
        if engine is None or self.problem or now - self.last < PUBLISH_SECONDS:
            return
        try:
            text = next((argument for argument in arguments if isinstance(argument, str)), "")
            sample = _SAMPLE.search(text)
            if sample:
                self.block.set_progress(RENDERING, int(sample.group(1)), int(sample.group(2)), "")
            self._publish(engine)
            self.last = now
        except Exception as error:
            self.problem = str(error)

    def _publish(self, engine):
        result = engine.get_result()
        if not len(result.layers):
            return
        source = result.layers[0].passes.find_by_name("Combined", "")
        if source is None or source.channels != 4:
            return
        # The buffer nobody reads: filled, and published only when the picture is not the one before.
        index, pixels = self.block.begin(*self.size)
        width, height = result.resolution_x, result.resolution_y
        if (width, height) == self.size:
            source.rect.foreach_get(pixels)
        else:
            # A region: Blender's result is no larger than it.
            part = np.empty(width * height * 4, dtype=np.float32)
            source.rect.foreach_get(part)
            left, bottom = self.corner
            frame = pixels.reshape(self.size[1], self.size[0], 4)
            frame[:] = 0.0
            place = frame[bottom:bottom + height, left:left + width]
            place[:] = part.reshape(height, width, 4)[:place.shape[0], :place.shape[1]]
        few = pixels[::max(1, pixels.size // 4096) | 1].tobytes()
        if few == self.shown or not any(few):
            return
        self.shown = few
        self.block.end(index)


def make_block(token):
    """The frame block of a background Blender, made for its first live render."""
    return FrameBlock(token)
