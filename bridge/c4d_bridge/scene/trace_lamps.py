# SPDX-License-Identifier: GPL-3.0-or-later
"""The lamps of trace sets (trace_sets.py): shadows of lamps, and the light of hidden objects that glow, by Blender's light linking.

Every lamp is made as often as there are different sets of objects that cast no shadow: a further lamp for each group of asking
objects, lighting that group alone and without the shadows of what is hidden from it; the lamp itself lights the rest. Exact, in
Cycles and Eevee. The link collections are shared where two say the same, and counted: Blender tells only so many apart.

An environment that lights only some objects is lights too (environments.py), up to 65 of them on one link collection. They are
divided as one: all its lights for a group share a collection again. Lamps follow the rays `shadow`, environments
`environment_shadow`, whether Blender has them as lights or as its world (trace_sets.py, which needs Open Shading Language for it).
"""

import bpy

from . import environments

# Blender tells 64 light linking collections apart, for the light and for the shadows each, and 63 different memberships of
# objects in them (depsgraph_light_linking.hh, MAX_COLLECTION_ID and MAX_ID); what comes later is linked wrongly.
_LINK_COLLECTIONS = 64
_LINK_MEMBERSHIPS = 63


class _Links:
    """What a light linking collection says: the objects it includes and those it excludes, by name."""

    def __init__(self, collection=None):
        self.included, self.excluded = set(), set()
        if collection is not None:
            for obj, entry in zip(collection.objects, collection.collection_objects):
                (self.excluded if entry.light_linking.link_state == 'EXCLUDE' else self.included).add(obj.name)

    def reaches(self, name):
        return name not in self.excluded and (not self.included or name in self.included)

    def without(self, names, nobody):
        """The same less some objects. Blender takes a collection that includes nothing for everything: `nobody`, the light
        itself, which shades nothing, stands for nothing."""
        links = _Links()
        if self.included:
            links.included = (self.included - self.excluded - names) or {nobody}
        else:
            links.excluded = self.excluded | names
        return links

    def key(self):
        return frozenset(self.included), frozenset(self.excluded)


def shadow_groups(sets, kind):
    """Who sees no shadow of whom, for `shadow` or `environment_shadow`: [(asking ids, hidden ids)], every asking item in one group."""
    without = {}
    for asking, hidden, rays, _itself in sets:
        if kind in rays:
            for item_id in asking:
                without[item_id] = without.get(item_id, frozenset()) | (hidden - {item_id})
    groups = {}
    for item_id, hidden in without.items():
        if hidden:
            groups.setdefault(hidden, set()).add(item_id)
    return sorted(((asking, hidden) for hidden, asking in groups.items()), key=lambda group: sorted(group[0]))


def object_names(scene, item_ids):
    return {scene.objects[item_id].name for item_id in item_ids if item_id in scene.objects}


def split_lamps(scene, room):
    """After the lights are linked (lights.apply_links), which gave every lamp and environment its own lists: further lamps for each
    group of objects that miss some shadows, lighting that group alone and without those shadows; the lamp itself lights the rest.
    `room`: Blender can tell the lists there are apart; without it nothing is divided. Returns whether trace sets ask for anything
    here."""
    state = scene.trace
    before, state.collections = state.collections, {}
    kept = set()
    wanted = bool(state.shadow_groups or state.far_groups or state.linked)
    # (A look-up by name in Blender's own list walks all of it.)
    links = _LinkTable(scene, before, {obj.name: obj for obj in bpy.data.objects}) if wanted and room else None
    _link_glow(scene, links)
    if links is not None:
        for groups, light_ids in ((state.shadow_groups, [item_id for item_id, obj in scene.objects.items() if obj.type == 'LIGHT']), (state.far_groups, scene.environments)):
            limit = 0       # how many groups the last one that did not get all of them got
            for light_id in sorted(light_ids) if groups else ():
                limit = _split_light(scene, light_id, groups, links, limit, kept)
        if links.left:
            left = sorted(links.left)
            named = ", ".join(f'"{name}"' for name in left[:5]) + (f" and {len(left) - 5} more" if len(left) > 5 else "")
            state.tell(scene, f"Trace sets: Blender tells {_LINK_COLLECTIONS} sets of light linking apart, and the scene needs more: shadows and light stay on {named}.")
    for key in [key for key in state.lamps if key not in kept]:
        lamp = state.lamps.pop(key)
        try:
            bpy.data.objects.remove(lamp)
        except ReferenceError:
            pass
    for collection in before.values():      # those nothing asked for again
        try:
            bpy.data.collections.remove(collection)
        except ReferenceError:
            pass
    return wanted


def _split_light(scene, light_id, groups, links, limit, kept):
    """One lamp, or all the lights of an environment, which have the same lists, and the further ones. `limit`: see split_lamps;
    returned as it is after this one."""
    state = scene.trace
    lamps = environments.lights_of(scene, light_id)
    if not lamps or not lamps[0].data.use_shadow:
        return limit
    nobody = lamps[0].name
    lights, shadows = _Links(lamps[0].light_linking.receiver_collection), _Links(lamps[0].light_linking.blocker_collection)
    wanted = []
    for asking, hidden in groups:
        lit = {name for name in object_names(scene, asking) if lights.reaches(name)}
        gone = {name for name in object_names(scene, hidden) if shadows.reaches(name)}
        if lit and gone:
            group = _Links()
            group.included = lit
            wanted.append((group, shadows.without(gone, nobody), asking))

    def rest_of(some):
        return lights.without(set().union(*(group.included for group, _shadows, _asking in some)), nobody)

    def fits(count):
        some = wanted[:count]
        needed = [(rest_of(some), "light")] + [(group, "light") for group, _shadows, _asking in some] + [(blockers, "shadow") for _group, blockers, _asking in some]
        return links.fits(needed, lamps)

    # As many groups as Blender can tell apart, the same first ones for every lamp.
    count = len(wanted)
    if count and not fits(count):
        # (What fitted the last lamp first: the same groups need no collection more.)
        low, high = limit if limit < count and fits(limit) else 0, count
        while high - low > 1:
            middle = (low + high) // 2
            low, high = (middle, high) if fits(middle) else (low, middle)
        count = limit = low
        links.left |= {state.name(item_id) for _group, _shadows, asking in wanted[count:] for item_id in asking}
    wanted = wanted[:count]
    if not wanted:
        return limit
    fits(count)
    links.keep()
    rest = links.collection(rest_of(wanted), "light")
    for lamp in lamps:
        lamp.light_linking.receiver_collection = rest
    for number, (group, blockers, _asking) in enumerate(wanted):
        receivers, blockers = links.collection(group, "light"), links.collection(blockers, "shadow")
        for index, lamp in enumerate(lamps):
            key = (light_id, number, index)
            further = _further(scene, key, lamp)
            kept.add(key)
            further.light_linking.receiver_collection = receivers
            further.light_linking.blocker_collection = blockers
    return limit


def _further(scene, key, lamp):
    """The further lamp of that key beside a lamp: the one there is, while it shows the same light, or a new one."""
    state = scene.trace
    further = state.lamps.get(key)
    try:
        alive = further is not None and further.data == lamp.data
    except ReferenceError:      # it went with the light it showed
        further, alive = None, False
    if not alive:
        if further is not None:
            bpy.data.objects.remove(further)
        further = lamp.copy()
        further.name = f"{key[0]}.trace{key[1] + 1}"
        bpy.context.scene.collection.objects.link(further)
        state.lamps[key] = further
    if further.matrix_world != lamp.matrix_world or not alive:
        further.matrix_world = lamp.matrix_world
    for flag in ("visible_diffuse", "visible_glossy", "visible_transmission", "visible_volume_scatter"):
        if getattr(further, flag) != getattr(lamp, flag):
            setattr(further, flag, getattr(lamp, flag))
    # The camera sees one of them, which is enough.
    further.visible_camera = False
    return further


class _LinkTable:
    """The link collections in use, shared where two say the same, and counted against Blender's limits."""

    def __init__(self, scene, before, known):
        self.state = state = scene.trace
        self.known = known      # Blender's objects by name
        self.before = before    # the collections of the last request, taken over where they still say the right thing
        self.tried = None
        self.left = set()       # what the user calls the asking objects there was no room for
        self.said = {"light": {}, "shadow": {}}     # role -> {object name of the light: _Links}
        # What trace sets linked for the last request is made anew: the further lamps, the glowing objects.
        ours = object_names(scene, state.glowing)
        for lamp in state.lamps.values():
            try:
                ours.add(lamp.name)
            except ReferenceError:
                pass
        for obj in bpy.context.scene.objects:
            if obj.name in ours:
                continue
            for role, collection in (("light", obj.light_linking.receiver_collection), ("shadow", obj.light_linking.blocker_collection)):
                if collection is not None:
                    # (By the collection, which the lights of an environment share and two lamps that say the same do not.)
                    self.said[role][obj.name] = (collection.name, _Links(collection))

    def fits(self, further, lamps):
        """Whether Blender can tell these links apart with those there are; keep() then counts them from now on."""
        said = {role: dict(table) for role, table in self.said.items()}
        for lamp in lamps:
            said["light"].pop(lamp.name, None)
        new = False
        for links, role in further:
            key = (role, links.key())
            new = new or key not in self.said[role]
            said[role][key] = (links.key(), links)
        if not new:
            self.tried = said       # the lists of a lamp before this one: they are counted already
            return True
        for table in said.values():
            collections = dict(table.values())
            if len(collections) > _LINK_COLLECTIONS:
                return False
            memberships = {}
            for number, links in enumerate(collections.values()):
                for name in links.included:
                    memberships.setdefault(name, set()).add((number, True))
                for name in links.excluded:
                    memberships.setdefault(name, set()).add((number, False))
            if len({frozenset(entry) for entry in memberships.values()}) > _LINK_MEMBERSHIPS:
                return False
        self.tried = said
        return True

    def keep(self):
        self.said = self.tried

    def collection(self, links, role):
        """The collection that says this, made when there is none."""
        return _link_collection(self.state, self.before, self.known, role, links)


def _link_collection(state, before, known, role, links):
    """The collection that says this: one made for this request, else one of the last request, which must still hold the same
    objects (one that was made anew has left it), else a new one."""
    key = (links.key(), role)
    if key in state.collections:
        return state.collections[key]
    members = {name for name in links.included | links.excluded if name in known}
    collection = before.pop(key, None)
    if collection is not None:
        try:
            if {obj.name for obj in collection.objects} != members:
                bpy.data.collections.remove(collection)
                collection = None
        except ReferenceError:
            collection = None
    if collection is None:
        collection = bpy.data.collections.new(f"trace_{role}_links")
        for name in sorted(members):
            collection.objects.link(known[name])
        for obj, entry in zip(collection.objects, collection.collection_objects):
            if obj.name in links.excluded:
                entry.light_linking.link_state = 'EXCLUDE'
    state.collections[key] = collection
    return collection


def _link_glow(scene, links):
    """The light of glowing items linked away from the objects that do not see it (trace_sets.py, _find_glowing)."""
    state = scene.trace
    linked = set()
    for item_id, asking in state.linked.items() if links is not None else ():
        away = _Links()
        away.excluded = object_names(scene, asking)
        if item_id not in scene.objects or not away.excluded:
            continue
        if not links.fits([(away, "light")], ()):
            links.left |= {state.name(name) for name in asking}
            continue
        links.keep()
        linked.add(item_id)
        scene.objects[item_id].light_linking.receiver_collection = links.collection(away, "light")
    for item_id in state.glowing - linked:
        if item_id in scene.objects:
            scene.objects[item_id].light_linking.receiver_collection = None
    state.glowing = linked
