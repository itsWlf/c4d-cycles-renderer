# SPDX-License-Identifier: Apache-2.0
"""Real lens designs for the Cycles Camera tag's lens type "Lens Simulation", model "Lens Design": the data, a ray tracer in numpy, and
what tools/make_lenses.py needs of a design to write its shader (the cardinal points, the best focus, fitted polynomials, the
distortion). It needs numpy and nothing else; Blender's own Python has it.

Written for this project from the textbook laws only (Snell's law on spheres, paraxial ray tracing, the method of least squares).
The numbers of each design are read from a patent that has expired, named in its "source".

Coordinates: lens units (every design is given for a focal length of 100). The axis z points from the sensor to the scene, as in a
Cycles camera shader. The front vertex is z = 0, everything behind it is negative. Rays travel from the sensor to the scene.
"""
import numpy as np

# Each design: the surfaces from the FRONT to the REAR as the patent lists them: radius (positive: convex to the scene, 0: plane),
# distance to the next surface, and the glass behind the surface (index nd, Abbe number; None: air). "stop": (index of the surface
# whose following air space holds the diaphragm, the fraction of that space). "fstop": the largest aperture the patent claims.
# "covers": the half angle of the field used here, degrees.
# From the patents: radii, distances, glasses, largest aperture. NOT from them (they do not say): where in the air space the
# diaphragm sits, and the free diameters of the surfaces, which decide the vignetting. "rim" is this project's choice: the free
# radius of every surface as a factor of the height at which the marginal ray of the axis passes it, for (front group, rear group).
# "number" is what the tag stores for the design (CYCLESCAMERA_LENSSIM_DESIGN): never change one, never give a retired one to
# another design. "label" is what the tag's menu shows: what the design is, never a maker's or a lens's name.
DESIGNS = {
    "double_gauss_1930": {
        "number": 1, "label": "Double Gauss f/1.4, 1930",
        "source": "US 1,786,916 (W. Merte, filed 1928, granted 30 December 1930), example 1",
        "surfaces": [
            (86.19, 11.10, (1.64238, 48.0)), (331.04, 1.70, None), (46.35, 16.07, (1.62377, 53.0)), (-1118.78, 2.22, (1.56926, 42.5)),
            (29.19, 19.58, None), (-39.81, 5.23, (1.64579, 34.0)), (52.10, 22.20, (1.64238, 48.0)), (-55.00, 11.74, None),
            (109.69, 11.62, (1.64238, 48.0)), (-68.20, 2.74, (1.67292, 32.2)), (-124.13, 0.0, None)],
        "stop": (4, 0.55), "fstop": 1.4, "covers": 25.0, "rim": (1.02, 1.04), "back_focus": None},
    "petzval_type_1950": {
        "number": 2, "label": "Petzval Type f/2, 1950",
        "source": "US 2,500,046 (W. Schade, filed 1948, granted 7 March 1950), figure 2",
        "surfaces": [
            (70.97, 15.0, (1.523, 58.6)), (-56.79, 4.5, (1.617, 38.5)), (0.0, 49.3, None), (119.91, 3.8, (1.649, 33.8)),
            (40.87, 0.9, None), (46.87, 7.5, (1.697, 56.1)), (-282.05, 0.0, None)],
        "stop": (2, 18.9 / 49.3), "fstop": 2.0, "covers": 20.0, "rim": (1.01, 1.25), "back_focus": 56.5},
    "triplet_1953": {
        "number": 3, "label": "Triplet f/3, 1953",
        "source": "US 2,645,157 (H. Lowenthal, filed 1952, granted 14 July 1953)",
        "surfaces": [
            (40.5, 6.0, (1.638, 55.5)), (-942.7, 9.2, None), (-50.5, 2.0, (1.648, 33.8)), (41.7, 9.9, None),
            (243.5, 6.0, (1.638, 55.5)), (-39.4, 0.0, None)],
        "stop": (3, 0.3), "fstop": 3.0, "covers": 28.0, "rim": (1.05, 1.15), "back_focus": 84.3},
}

LAMBDA_D, LAMBDA_F, LAMBDA_C = 0.58756, 0.48613, 0.65627        # micrometres


def cauchy(nd, v):
    """(A, B) of n = A + B / lambda^2 (micrometres) with the glass's nd and Abbe number."""
    b = (nd - 1.0) / (v * (LAMBDA_F ** -2 - LAMBDA_C ** -2))
    return nd - b * LAMBDA_D ** -2, b


class Lens:
    """A design turned into the order rays pass it here: from the rear vertex to the front."""

    def __init__(self, name):
        data = DESIGNS[name]
        self.name, self.data = name, data
        radii = [s[0] for s in data["surfaces"]]
        z, places = 0.0, []
        for _r, distance, _g in data["surfaces"]:
            places.append(z)
            z -= distance
        glasses = [s[2] for s in data["surfaces"]]              # behind each surface
        k, fraction = data["stop"]
        self.stop_z = places[k] - fraction * data["surfaces"][k][1]
        # Travelling from the sensor: surface i is entered from what is behind it and left into what is before it.
        self.surfaces = []
        for i in reversed(range(len(radii))):
            curvature = 0.0 if radii[i] == 0.0 else -1.0 / radii[i]     # (the centre of a front-convex surface lies towards the sensor)
            self.surfaces.append({"z": places[i], "c": curvature, "behind": glasses[i], "before": glasses[i - 1] if i else None})
        self.rear_z = self.surfaces[0]["z"]
        self._paraxial()
        self._rims()

    # -- indices ---------------------------------------------------------------------------------------------------------------
    @staticmethod
    def index(glass, wavelength):
        if glass is None:
            return 1.0
        a, b = cauchy(*glass)
        return a + b / wavelength ** 2

    # -- paraxial --------------------------------------------------------------------------------------------------------------
    def _paraxial_trace(self, y, u, start, order, wavelength=LAMBDA_D):
        """Paraxial height and slope through `order` surfaces, from the plane z = start, travelling towards larger z."""
        z = start
        for s in order:
            y = y + u * (s["z"] - z)
            z = s["z"]
            n1, n2 = self.index(s["behind"], wavelength), self.index(s["before"], wavelength)
            u = (n1 * u - y * s["c"] * (n2 - n1)) / n2
        return y, u, z

    def _paraxial(self):
        # Parallel light entering from the rear leaves through the front: its focus and the front principal plane.
        y, u, z = self._paraxial_trace(1.0, 0.0, self.rear_z, self.surfaces)
        self.focal = -1.0 / u
        self.front_focus = z - y / u
        self.front_principal = self.front_focus - self.focal
        # Matrix from the rear vertex plane to the front vertex plane.
        a, c, _ = self._paraxial_trace(1.0, 0.0, self.rear_z, self.surfaces)
        b, d, _ = self._paraxial_trace(0.0, 1.0, self.rear_z, self.surfaces)
        self.matrix = (a, b, c, d)
        # Light from infinity in front (slope 0 at the front) comes from the rear focus: y = -(d / c) at slope 1 ...
        self.back_focus = d / -c * 1.0                          # distance from the rear vertex to the focal plane, towards the sensor
        self.rear_principal = self.rear_z - self.back_focus + self.focal
        # The pupils: the images of the stop through what stands behind it (exit) and before it (entrance).
        rear = [s for s in self.surfaces if s["z"] < self.stop_z]
        front = [s for s in self.surfaces if s["z"] > self.stop_z]
        a, c, z = self._paraxial_trace(1.0, 0.0, self.rear_z, rear)
        b, d, z = self._paraxial_trace(0.0, 1.0, self.rear_z, rear)
        a, b = a + c * (self.stop_z - z), b + d * (self.stop_z - z)
        # A ray starting at the rear vertex plane at height y0 with slope u0 meets the stop at a y0 + b u0. The exit pupil is the
        # plane at distance e before the rear vertex plane (z = rear + e) on which that height depends on the place alone:
        # y0 = Y - e u0 -> a Y + (b - a e) u0, so e = b / a and the stop's height is a Y.
        self.exit_pupil = self.rear_z + b / a
        self.exit_scale = 1.0 / a                               # exit pupil height for a stop height of 1
        a, c, z = self._paraxial_trace(1.0, 0.0, self.stop_z, front)
        b, d, z = self._paraxial_trace(0.0, 1.0, self.stop_z, front)
        # From the stop's middle with slope 1 the ray leaves with height b and slope d: it seems to come from z - b / d.
        self.entrance_pupil = z - b / d
        self.entrance_scale = 1.0 / d                           # entrance pupil height for a stop height of 1 (air on both sides)
        self.stop_radius = 0.5 * self.focal / self.data["fstop"] / self.entrance_scale
        self.exit_radius = self.stop_radius * self.exit_scale

    # -- the real rays ---------------------------------------------------------------------------------------------------------
    def trace(self, p, d, wavelength=LAMBDA_D, rims=True, stop=None, record=False):
        """Rays (arrays of points and unit directions, n x 3) from behind the rear element to the front vertex plane. Returns
        (p, d, alive, stop point, the largest height over rim) with p on the plane of the front vertex. `stop`: the diaphragm's radius."""
        p, d = np.array(p, float), np.array(d, float)
        alive = np.ones(len(p), bool)
        at_stop, seen, heights, places = None, False, [], []
        for i, s in enumerate(self.surfaces):
            if not seen and s["z"] > self.stop_z:
                t = (self.stop_z - p[:, 2]) / d[:, 2]
                at_stop = p[:, :2] + d[:, :2] * t[:, None]
                if stop is not None:
                    alive &= np.hypot(*at_stop.T) <= stop
                seen = True
            t = (s["z"] - p[:, 2]) / d[:, 2]
            q = p + d * t[:, None]
            q[:, 2] = 0.0
            c = s["c"]
            f = c * (q[:, 0] ** 2 + q[:, 1] ** 2)
            g = d[:, 2] - c * (q[:, 0] * d[:, 0] + q[:, 1] * d[:, 1])
            root = g * g - c * f
            alive &= root > 0
            cos_in = np.sqrt(np.maximum(root, 1e-12))
            t = f / (g + cos_in)
            q = q + d * t[:, None]
            height = np.hypot(q[:, 0], q[:, 1])
            heights.append(height)
            places.append(q[:, :2].copy())
            if rims:
                alive &= height <= self.rims[i]
            normal = -c * q
            normal[:, 2] += 1.0
            mu = self.index(s["behind"], wavelength) / self.index(s["before"], wavelength)
            under = 1.0 - mu * mu * (1.0 - root)
            alive &= under > 0
            cos_out = np.sqrt(np.maximum(under, 1e-12))
            d = mu * d + (cos_out - mu * cos_in)[:, None] * normal
            d /= np.linalg.norm(d, axis=1)[:, None]
            p = q
            p[:, 2] += s["z"]
        t = -p[:, 2] / d[:, 2]
        p = p + d * t[:, None]
        self.places = places                                    # (where the rays passed each surface, for Fit)
        return (p, d, alive, at_stop, heights) if record else (p, d, alive, at_stop)

    def _rims(self):
        """Free radii: where the marginal ray of the axis at the largest aperture passes each surface, times "rim"."""
        self.rims = [1e9] * len(self.surfaces)
        # Aim from the focal plane's middle: the ray that meets the stop at its radius.
        start = np.array([[0.0, 0.0, self.rear_z - self.back_focus]])
        target = self.exit_radius
        for _ in range(30):
            aim = np.array([[0.0, target, self.exit_pupil]]) - start
            aim /= np.linalg.norm(aim)
            _p, _d, _a, at, heights = self.trace(start, aim, record=True, rims=False)
            target *= self.stop_radius / at[0, 1]
        front, rear = self.data["rim"]
        self.rims = [float(h[0]) * (front if s["z"] > self.stop_z else rear) for h, s in zip(heights, self.surfaces)]
        # A surface cannot be wider than its sphere.
        self.rims = [min(r, 0.98 / abs(s["c"])) if s["c"] else r for r, s in zip(self.rims, self.surfaces)]

    # -- what the shaders need ---------------------------------------------------------------------------------------------------
    def rays_from(self, height, points):
        """Rays from the sensor point (0, height) at the infinity focus towards `points` (n x 2) of the exit pupil's plane."""
        start = np.array([0.0, height, self.rear_z - self.back_focus])
        aim = np.column_stack([points, np.full(len(points), self.exit_pupil)]) - start
        aim /= np.linalg.norm(aim, axis=1)[:, None]
        # (an exit pupil behind the sensor would turn the rays round; none of the designs has one)
        return np.repeat(start[None], len(points), 0), aim

    def max_height(self):
        return self.focal * np.tan(np.radians(self.data["covers"]))

    def chief_tangent(self, height):
        """The tangent of the angle to the axis at which the ray from the sensor height `height` (at the infinity focus) through
        the diaphragm's middle leaves the lens, found by Newton steps on the tracer."""
        y, e = 0.0, 1e-3 * self.exit_radius
        for _ in range(60):
            at = self.trace(*self.rays_from(height, np.array([[0.0, y], [0.0, y + e]])), rims=False)[3]
            step = at[0, 1] * e / (at[1, 1] - at[0, 1])
            y -= float(np.clip(step, -0.2 * self.exit_radius, 0.2 * self.exit_radius))
        _p, d, _alive, at = self.trace(*self.rays_from(height, np.array([[0.0, y]])), rims=False)
        if abs(at[0, 1]) > 1e-6 * self.stop_radius:
            raise ValueError(f"{self.name}: no ray through the diaphragm's middle from the height {height}")
        return float(-d[0, 1] / d[0, 2])

    def distortion(self, reach=0.9):
        """(d1, d2, d3) of the lens's distortion, for the camera that stands in where the shader cannot run: the tangent of the
        chief ray's angle at the sensor height b (a share of the largest the design covers) is b H / f (1 + d1 b^2 + d2 b^4 +
        d3 b^6), H that largest height and f the focal length. Positive: barrel. Fitted by least squares up to `reach` of the
        height. Three numbers because two do not say the double Gauss, whose distortion rises steeply towards the edge of its
        field (0.35 % at 0.2 of it, 1.47 % at 0.4, 7.9 % at 0.8, 16 % at 0.95): two were 0.35 % short at 0.4 to 0.5; three are
        within 0.07 % up to 0.8 and 0.14 % at 0.9, and let go of the last twentieth, where the design is all but dark (1.5 % at
        0.95). The other two designs are said within 0.01 %."""
        b = np.linspace(0.05, reach, 35)
        ratio = np.array([self.chief_tangent(share * self.max_height()) for share in b]) / (b * self.max_height() / self.focal)
        fit = np.linalg.lstsq(np.column_stack([b ** 2, b ** 4, b ** 6]), ratio - 1.0, rcond=None)[0]
        return float(fit[0]), float(fit[1]), float(fit[2])

    def pupil_table(self, count=17, grid=281, small=0.4):
        """For `count` sensor heights: the box around what passes of the exit pupil at the largest aperture (y from, y to, half
        width in x), where the stop's middle lies, and how far the image of a stop opened to the share a reaches from there down, up
        and across, each as a (s + g a^2) (the image of a wide stop is larger than its share: the pupil has faults of its own).
        The last column: the area that passes."""
        rows = []
        r = self.exit_radius * 2.0
        axis = np.linspace(-r, r, grid)
        xx, yy = np.meshgrid(axis, axis)
        points = np.column_stack([xx.ravel(), yy.ravel()])
        near = np.column_stack([np.zeros(4001), np.linspace(-r, r, 4001)])
        half = 0.5 * (axis[1] - axis[0])
        for h in np.linspace(0.0, self.max_height(), count):
            alive = self.trace(*self.rays_from(h, points), stop=self.stop_radius)[2]
            _p, _d, real, at = self.trace(*self.rays_from(h, points), rims=False)
            _p, _d, real_near, at_near = self.trace(*self.rays_from(h, near), rims=False)
            middle = near[np.argmin(np.where(real_near, np.abs(at_near[:, 1]), 1e9)), 1]
            reach = []
            for a in (small, 1.0):
                inside = points[real & (np.hypot(*at.T) <= a * self.stop_radius)]
                reach.append((middle - inside[:, 1].min() + half, inside[:, 1].max() - middle + half, np.abs(inside[:, 0]).max() + half))
            pairs = []
            for low, full in zip(*reach):
                g = (full - low / small) / (1.0 - small ** 2)
                pairs += [full - g, g]
            got = points[alive] if alive.any() else np.zeros((1, 2))
            rows.append((got[:, 1].min() - half, got[:, 1].max() + half, np.abs(got[:, 0]).max() + half, middle, *pairs, alive.sum() * 4 * half * half))
        return np.array(rows)

    def best_focus(self, openings=(1.0, 0.85, 0.7, 0.55, 0.4, 0.25)):
        """How far from the paraxial focal plane towards the lens the smallest spot of the axis lies (rms), as a polynomial in the
        square of the opening (1: the largest aperture): coefficients of a^2 and a^4."""
        found = []
        for a in openings:
            n = 400
            radius = np.sqrt((np.arange(n) + 0.5) / n) * self.entrance_scale * self.stop_radius * a
            # Backwards through the lens is the same path: parallel rays entering the front, by a mirrored copy.
            y, u = self._from_front(radius)
            # The spot at distance q behind the rear vertex: y + u q; rms over the disc's area.
            q = -(np.mean(y * u) / np.mean(u * u))
            found.append(self.back_focus - q)
        a2 = np.array(openings) ** 2
        m = np.column_stack([a2, a2 ** 2])
        fit = np.linalg.lstsq(m, np.array(found), rcond=None)[0]
        return fit, found

    def _from_front(self, heights, wavelength=LAMBDA_D):
        """Meridional rays parallel to the axis entering the front at `heights`: height at the rear vertex plane and slope (per
        unit of distance towards the sensor)."""
        y = np.array(heights, float)
        z = np.zeros_like(y)
        sin_, cos_ = np.zeros_like(y), np.ones_like(y)          # direction (sin, cos), cos towards the sensor
        for s in reversed(self.surfaces):
            c = -s["c"]                                         # curvature seen travelling the other way
            vertex = -s["z"]
            t = (vertex - z) / cos_
            y = y + sin_ * t
            f = c * y * y
            g = cos_ - c * y * sin_
            cos_in = np.sqrt(np.maximum(g * g - c * f, 1e-12))
            t = f / (g + cos_in)
            y = y + sin_ * t
            zz = cos_ * t
            mu = self.index(s["before"], wavelength) / self.index(s["behind"], wavelength)
            cos_out = np.sqrt(np.maximum(1 - mu * mu * (1 - cos_in ** 2), 1e-12))
            k = cos_out - mu * cos_in
            sin_, cos_ = mu * sin_ + k * (-c * y), mu * cos_ + k * (1 - c * zz)
            z = vertex + zz
        rear = -self.rear_z
        y = y + sin_ / cos_ * (rear - z)
        return y, sin_ / cos_


def monomials(degree):
    """Exponents (i, j, k) of |b|^2, b.a, |a|^2 with i + j + k <= degree: every term a lens with an axis of symmetry can have."""
    return [(i, j, k) for i in range(degree + 1) for j in range(degree + 1 - i) for k in range(degree + 1 - i - j)]


def basis(b, a, degree):
    u, v, w = b * b, b * a[:, 1], (a * a).sum(1)
    return np.column_stack([u ** i * v ** j * w ** k for i, j, k in monomials(degree)])


class Fit:
    """The lens as polynomials: from the sensor point b (on the infinity focal plane, as a share of the largest height) and the point
    a of the diaphragm (as a share of its full radius) to the ray in front of the lens: its point on the front surface and its
    direction's x and y, each as b F + a G with F, G polynomials in |b|^2, b.a and |a|^2; the point on the rear surface and the
    point at which the ray crosses the exit pupil's plane behind the lens the same way (the second says where a sensor that was
    moved back for a near focus sends its ray: the diaphragm's point alone says it only as well as the glass behind the diaphragm
    images it, which put the direction off by 6e-4 rad rms at the double Gauss focused at 2 m, fifteen times the fit's own
    error); and the weight (how much solid angle a piece of the diaphragm stands for)."""

    def __init__(self, lens, degree=4, count=60000, wavelength=LAMBDA_D, seed=1, weight_degree=3):
        self.lens, self.degree, self.weight_degree = lens, degree, weight_degree
        self.scale_b, self.scale_a = lens.max_height(), lens.stop_radius
        b, a, pos, dirs, rear, pupil, weight, ok = self._samples(count, wavelength, seed)
        self.count = int(ok.sum())
        m = basis(b[ok], a[ok], degree)
        self.pos, self.pos_error = self._solve(m, b[ok], a[ok], pos[ok])
        self.dir, self.dir_error = self._solve(m, b[ok], a[ok], dirs[ok])
        self.rear, self.rear_error = self._solve(m, b[ok], a[ok], rear[ok])
        self.pupil, self.pupil_error = self._solve(m, b[ok], a[ok], pupil[ok])
        mw = basis(b[ok], a[ok], weight_degree)
        self.weight = np.linalg.lstsq(mw, weight[ok], rcond=None)[0]
        self.weight_error = float(np.sqrt(np.mean((mw @ self.weight - weight[ok]) ** 2)))

    def _samples(self, count, wavelength, seed):
        lens, rng = self.lens, np.random.default_rng(seed)
        b = rng.random(count) ** 0.5
        r, t = lens.exit_radius * 1.45 * np.sqrt(rng.random(count)), 2 * np.pi * rng.random(count)
        points = np.column_stack([r * np.cos(t), r * np.sin(t)])

        def run(points):
            start = np.column_stack([np.zeros(count), b * self.scale_b, np.full(count, lens.rear_z - lens.back_focus)])
            aim = np.column_stack([points, np.full(count, lens.exit_pupil)]) - start
            length = np.linalg.norm(aim, axis=1)
            aim /= length[:, None]
            p, d, alive, at, heights = lens.trace(start, aim, wavelength, rims=False, record=True)
            rear, front = lens.places[0], lens.places[-1]
            solid = aim[:, 2] ** 4 / (lens.exit_pupil - start[0, 2]) ** 2      # cos theta d(solid angle) / d(pupil area)
            return front, d[:, :2], alive, at, heights, rear, solid

        pos, dirs, alive, at, heights, back, solid = run(points)
        e = 1e-3 * lens.exit_radius
        ax = run(points + [e, 0.0])[3]
        ay = run(points + [0.0, e])[3]
        jacobian = np.abs((ax[:, 0] - at[:, 0]) * (ay[:, 1] - at[:, 1]) - (ax[:, 1] - at[:, 1]) * (ay[:, 0] - at[:, 0])) / e ** 2
        weight = solid / np.maximum(jacobian, 1e-9)
        # On the axis, through the middle: 1.
        weight *= (lens.exit_pupil - (lens.rear_z - lens.back_focus)) ** 2 / lens.exit_scale ** 2
        a = at / self.scale_a
        # Only rays that could pass: within the diaphragm and a little outside the rims (a fit is good only where it saw rays).
        ok = alive & (np.hypot(*a.T) <= 1.02)
        for h, rim in zip(heights, lens.rims):
            ok &= h <= rim * 1.08
        return b, a, pos, dirs, back, points, weight, ok

    def _solve(self, m, b, a, out):
        """Least squares of both components at once: y = b F + a_y G, x = a_x G."""
        rows_y = np.hstack([m * b[:, None], m * a[:, 1:2]])
        rows_x = np.hstack([np.zeros_like(m), m * a[:, 0:1]])
        system, values = np.vstack([rows_y, rows_x]), np.concatenate([out[:, 1], out[:, 0]])
        fit = np.linalg.lstsq(system, values, rcond=None)[0]
        error = system @ fit - values
        n = m.shape[1]
        return (fit[:n], fit[n:]), (float(np.sqrt(np.mean(error ** 2))), float(np.abs(error).max()))


def report(name):
    """What the tracer says of a design, to hold against its patent: lines of text."""
    lens = Lens(name)
    focus, found = lens.best_focus()
    lines = [f"{name}: {lens.data['source']}",
             f"  focal length {lens.focal:.3f} (100), back focus {lens.back_focus:.3f} ({lens.data['back_focus']}), entrance pupil "
             f"{lens.entrance_pupil:.2f} behind the front vertex, exit pupil {lens.exit_pupil - lens.rear_z:.2f} before the rear one",
             f"  stop radius {lens.stop_radius:.2f}, rims rear to front {[round(r, 1) for r in lens.rims]}",
             f"  best focus towards the lens from the paraxial one: full opening {found[0]:.3f}, half {found[3]:.3f}"]
    table = lens.pupil_table(count=6)
    lines.append("  light through the pupil from the middle to the edge of the field: " + str(np.round(table[:, -1] / table[0, -1], 3)))
    for degree in (2, 3, 4, 5):
        fit = Fit(lens, degree, 30000)
        lines.append(f"  polynomial, {len(monomials(degree))} terms ({fit.count} rays): direction off by rms {fit.dir_error[0]:.2e}, "
                     f"most {fit.dir_error[1]:.2e}; point rms {fit.pos_error[0]:.2e}; weight rms {fit.weight_error:.2e}")
    return lines


if __name__ == "__main__":
    for design in DESIGNS:
        print("\n".join(report(design)))
