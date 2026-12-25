# SPDX-License-Identifier: GPL-3.0-or-later
"""The sun of Blender's Sky Texture as a plain Sun light, for an environment that is made of lights (environments.py).

In a light's node tree the Sky Texture with its sun disc on gives neither the disc nor the right sky (measured: a tenth of
the light), so there the disc is switched off and the sun shines as a light of its own. How bright it is was measured: a white
matt plane that faces the sun, under a world with the disc less the same world without it, Blender 5.3.1
(docs/reference/blender.md, "Linked environments"). It does not depend on the disc's size.
"""

import math

import numpy as np
from mathutils import Color

# Per kind of sky and elevation in degrees: what the plane sends back, a pi-th of the irradiance (linear Rec.709), at the node's
# defaults (100 m, every density 1), and what a density of 1 of air, aerosols and ozone takes from it, as optical depths per
# channel: another density takes as many times that.
# (The single scattering sun knows no ozone.) Preetham and Hosek / Wilkie have no disc.
_SUNS = {
    "MULTIPLE_SCATTERING": (
        (0.3, (2.395, 0.3736, 0.0001104), (1.604, 3.203, 11.19), (1.13, 1.27, 0), (0.3836, 0.4234, 0)),
        (1, (5.703, 1.273, 0.0001), (1.249, 2.6, 12.07), (0.6364, 0.7321, 0), (0.3793, 0.4021, 0)),
        (2, (10.75, 3.367, 0.02208), (0.9021, 1.976, 7.103), (0.3649, 0.4273, 1.633), (0.3646, 0.3685, 0)),
        (3, (15.39, 6.018, 0.5215), (0.6864, 1.56, 4.124), (0.2475, 0.2931, 0.4795), (0.3417, 0.3323, 0)),
        (5, (22.97, 11.7, 2.669), (0.4502, 1.069, 2.651), (0.1455, 0.1751, 0.2455), (0.2896, 0.2673, 0)),
        (7.5, (29.73, 18.01, 6.45), (0.3098, 0.7529, 1.851), (0.09375, 0.114, 0.1548), (0.2333, 0.2073, 0)),
        (10, (34.44, 22.98, 10.34), (0.2349, 0.577, 1.419), (0.06848, 0.08378, 0.1125), (0.1916, 0.1666, 0)),
        (15, (40.33, 29.81, 16.87), (0.1586, 0.3923, 0.9682), (0.04474, 0.05502, 0.07336), (0.139, 0.1181, 0)),
        (20, (43.79, 34.1, 21.65), (0.1201, 0.2979, 0.7373), (0.03328, 0.04107, 0.05468), (0.1088, 0.09133, 0)),
        (30, (47.58, 39.01, 27.75), (0.08217, 0.204, 0.5069), (0.02247, 0.02782, 0.03701), (0.07642, 0.06342, 0)),
        (45, (50.18, 42.52, 32.53), (0.05818, 0.1443, 0.3593), (0.0158, 0.01957, 0.02599), (0.05481, 0.04516, 0)),
        (60, (51.38, 44.18, 34.9), (0.04737, 0.1177, 0.2935), (0.01286, 0.01595, 0.0212), (0.045, 0.03696, 0)),
    ),
    "SINGLE_SCATTERING": (
        (0.3, (1.763, 0.3686, 0.0001), (1.7, 3.134, 11.28), (1.618, 1.571, 0), (0, 0, 0)),
        (1, (4.795, 1.295, 0.0001), (1.354, 2.533, 11.93), (1.011, 0.9956, 0), (6.357e-05, 4.266e-05, 0)),
        (2, (10.15, 3.571, 0.0287), (1.008, 1.922, 6.674), (0.6235, 0.6193, 0.4861), (0, 0, 0.002173)),
        (3, (15.26, 6.436, 0.5388), (0.7854, 1.518, 3.927), (0.4416, 0.4401, 0.4313), (4.452e-05, 5.469e-05, 0.0001128)),
        (5, (23.27, 12.24, 2.676), (0.5313, 1.043, 2.493), (0.2751, 0.2748, 0.2737), (0, 0, 4.421e-05)),
        (7.5, (29.82, 18.18, 6.294), (0.3725, 0.7369, 1.727), (0.1859, 0.1859, 0.1857), (0, 0, 1.473e-05)),
        (10, (34.06, 22.58, 9.899), (0.2854, 0.566, 1.319), (0.1405, 0.1404, 0.1403), (5.977e-06, 3.118e-06, 0)),
        (15, (39.05, 28.32, 15.81), (0.1943, 0.3853, 0.897), (0.09454, 0.09453, 0.09451), (0, 0, 1.056e-05)),
        (20, (41.86, 31.78, 20.06), (0.1479, 0.2927, 0.682), (0.07158, 0.07158, 0.07157), (3.052e-07, 0, 0)),
        (30, (44.84, 35.65, 25.41), (0.1016, 0.2006, 0.4681), (0.04901, 0.04901, 0.04901), (0, 0, 0)),
        (45, (46.86, 38.35, 29.55), (0.07202, 0.1418, 0.3315), (0.03468, 0.03468, 0.03468), (0, 0, 1.324e-06)),
        (60, (47.78, 39.62, 31.6), (0.05892, 0.1158, 0.2708), (0.02831, 0.02831, 0.0283), (0, 0, 0)),
    ),
}
_ALTITUDE = 100.0
# The heights over which air and aerosols thin out to 1 / e, in metres (Earth's): another altitude takes less of them.
_AIR_HEIGHT, _AEROSOL_HEIGHT = 8000.0, 1200.0
# Between two elevations of the table the logarithms run straight over this measure of the way through the air (within 1.5 % from 5
# degrees up where an entry was left out, 5 % at 2 degrees; the blue of a sun that low is next to nothing).
_LOW = 0.02


def _way(elevation):
    return 1.0 / (math.sin(elevation) + _LOW)


def has_disc(props):
    """Whether a Sky Texture with these properties shows a sun disc (Blender's own defaults where one is not named)."""
    return props.get("sky_type", "MULTIPLE_SCATTERING") in _SUNS and bool(props.get("sun_disc", True))


def irradiance(props):
    """What the disc of a Sky Texture gives a surface that faces it, r, g, b in the scene's working colour space, all 0 below the
    horizon."""
    elevation = float(props.get("sun_elevation", math.radians(15.0)))
    if elevation <= 0.0 or elevation >= math.pi:
        return (0.0, 0.0, 0.0)
    if elevation > math.pi / 2:
        elevation = math.pi - elevation
    table = _SUNS[props.get("sky_type", "MULTIPLE_SCATTERING")]
    ways = [_way(math.radians(row[0])) for row in table]
    way = _way(max(elevation, math.radians(table[0][0])))

    def at(column):
        """The column's r, g, b at this way through the air; beyond the table's last elevation in proportion to the way."""
        values = np.array([row[column] for row in table], float)
        if column == 1:
            values = np.log(np.maximum(values, 1e-6))
        if way < ways[-1]:
            slope = (values[-1] - values[-2]) / (ways[-1] - ways[-2])
            return values[-1] + slope * (way - ways[-1])
        return np.array([np.interp(way, ways[::-1], values[::-1, channel]) for channel in range(3)])

    above = float(props.get("altitude", _ALTITUDE)) - _ALTITUDE
    air = float(props.get("air_density", 1.0)) * math.exp(-above / _AIR_HEIGHT)
    aerosols = float(props.get("aerosol_density", 1.0)) * math.exp(-above / _AEROSOL_HEIGHT)
    ozone = float(props.get("ozone_density", 1.0))
    depths = at(2), at(3), at(4)
    logarithm = at(1) + (1.0 - air) * depths[0] + (1.0 - aerosols) * depths[1] + (1.0 - ozone) * depths[2]
    # Never brighter than without any air in the way, which a depth measured near the horizon would come to.
    highest = np.log(np.array(table[-1][1])) + np.array(table[-1][2]) + np.array(table[-1][3]) + np.array(table[-1][4])
    color = Color(np.exp(np.minimum(logarithm, highest)) * math.pi * float(props.get("sun_intensity", 1.0)))
    return tuple(max(0.0, value) for value in color.from_rec709_linear_to_scene_linear())


def direction(props):
    """Where the sun stands, as a unit vector in Blender's axes."""
    elevation, rotation = float(props.get("sun_elevation", math.radians(15.0))), float(props.get("sun_rotation", 0.0))
    return math.cos(elevation) * math.sin(rotation), math.cos(elevation) * math.cos(rotation), math.sin(elevation)
