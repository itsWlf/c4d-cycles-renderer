// SPDX-License-Identifier: Apache-2.0
// Reading an X-Particles emitter's particles through Cinema 4D's Python (xparticles_reader.h): the plugin's own script,
// then how it is run (GePython, lib_py.h, the same in the four SDKs) and how the numbers come back.

#include "c4d.h"
#include "lib_py.h"

#include "xparticles_reader.h"

namespace cyclesrender
{

namespace
{

// The script, run in a Python namespace of its own for each read. The plugin sets `cr_emitter` (the object) and
// `cr_fields` (one letter per kind, in the order of the block), calls cr_read(), which walks the live particles once and
// keeps their numbers as one block of 32-bit floats, column after column, returning their count (-1: no module `xparticles`,
// -2: not an emitter, -3: the module is there but failed to load); then it sets `cr_address` and `cr_size` (a block of its own, as text) and calls cr_copy(). The loop is
// written for the fields asked (exec): one call per kind and particle is the cost (docs/reference/c4d-sdk.md, "X-Particles").
const maxon::Char* const READER_SCRIPT =
	"# SPDX-License-Identifier: Apache-2.0\n"
	"# Cycles Render: the live particles of one X-Particles emitter, read through X-Particles' module `xparticles`\n"
	"# (plugin/cyclesrender/source/scene/xparticles_reader.cpp).\n"
	"import array\n"
	"import ctypes\n"
	"_missing = False\n"
	"try:\n"
	"    import xparticles\n"
	"except ImportError:\n"
	"    xparticles = None\n"
	"    _missing = True\n"
	"except Exception:\n"
	"    xparticles = None\n"
	"\n"
	"_READ = {\n"
	"    \"P\": \"v = p.GetPosition(); P((v.x, v.y, v.z))\",\n"
	"    \"R\": \"R(p.GetRadius())\",\n"
	"    \"C\": \"c = p.GetColor(); C((c.x, c.y, c.z, 1.0))\",\n"
	"    \"I\": \"I(p.GetID())\",\n"
	"    \"A\": \"A(p.GetTime())\",\n"
	"    \"L\": \"L(p.GetLife())\",\n"
	"    \"D\": \"D(p.GetDistanceTravelled())\",\n"
	"    \"V\": \"w = p.GetVelocity(); V((w.x, w.y, w.z))\",\n"
	"    \"S\": \"S(p.GetSpeed())\",\n"
	"    \"M\": \"M(p.GetMass())\",\n"
	"    \"T\": \"T(p.GetTemperature())\",\n"
	"    \"N\": \"N(p.GetDensity())\",\n"
	"    \"F\": \"F(p.GetFire())\",\n"
	"    \"U\": \"U(p.GetFuel())\",\n"
	"    \"K\": \"K(p.GetSmoke())\",\n"
	"    \"G\": \"G(p.GetGroupID())\",\n"
	"}\n"
	"_block = None\n"
	"\n"
	"\n"
	"def _loop(fields):\n"
	"    lines = [\"def run(p, hidden):\"]\n"
	"    for f in fields:\n"
	"        lines.append(\"    %s_ = []; %s = %s_.%s\" % (f, f, f, \"extend\" if f in \"PCV\" else \"append\"))\n"
	"    lines.append(\"    while p is not None:\")\n"
	"    lines.append(\"        if not p.GetFlags() & hidden:\")\n"
	"    lines.extend(\"            \" + _READ[f] for f in fields)\n"
	"    lines.append(\"        p = p.GetNext()\")\n"
	"    lines.append(\"    return [%s]\" % \", \".join(f + \"_\" for f in fields))\n"
	"    space = {}\n"
	"    exec(\"\\n\".join(lines), space)\n"
	"    return space[\"run\"]\n"
	"\n"
	"\n"
	"def cr_read():\n"
	"    global _block\n"
	"    _block = None\n"
	"    if xparticles is None:\n"
	"        return -1 if _missing else -3\n"
	"    emitter = xparticles.ToEmitter(cr_emitter)\n"
	"    if emitter is None:\n"
	"        return -2\n"
	"    columns = _loop(cr_fields)(emitter.GetFirstAlive(), xparticles.XPARTICLE_FLAGS_INVISIBLE)\n"
	"    _block = b\"\".join(array.array(\"f\", column).tobytes() for column in columns)\n"
	"    return len(columns[cr_fields.index(\"R\")])\n"
	"\n"
	"\n"
	"def cr_copy():\n"
	"    global _block\n"
	"    block, _block = _block, None\n"
	"    if block is None or len(block) != int(cr_size):\n"
	"        return 0\n"
	"    ctypes.memmove(int(cr_address), block, len(block))\n"
	"    return 1\n";

// One kind of particle data the script reads besides place, radius and colour: its letter in the script.
struct Field
{
	ELEMENT which;
	maxon::Char letter;
};

// In the order of the block after "PRC" (place 3, radius 1, colour 4 numbers per particle).
const Field OPTIONAL_FIELDS[] =
{
	{ ELEMENT::PARTICLE_ID, 'I' },
	{ ELEMENT::PARTICLE_AGE, 'A' },
	{ ELEMENT::PARTICLE_LIFETIME, 'L' },
	{ ELEMENT::PARTICLE_DISTANCE, 'D' },
	{ ELEMENT::PARTICLE_VELOCITY, 'V' },
	{ ELEMENT::PARTICLE_SPEED, 'S' },
	{ ELEMENT::PARTICLE_MASS, 'M' },
	{ ELEMENT::PARTICLE_TEMPERATURE, 'T' },
	{ ELEMENT::PARTICLE_DENSITY, 'N' },
	{ ELEMENT::PARTICLE_FIRE, 'F' },
	{ ELEMENT::PARTICLE_FUEL, 'U' },
	{ ELEMENT::PARTICLE_SMOKE, 'K' },
	{ ELEMENT::PARTICLE_GROUP, 'G' },
};

// A whole number Python handed back (an int arrives as a 32- or 64-bit number), or @p otherwise.
maxon::Int64 WholeNumber(const cinema::GeData& data, maxon::Int64 otherwise)
{
	switch (data.GetType())
	{
		case cinema::DA_LONG:
			return data.GetInt32();
		case cinema::DA_LLONG:
			return data.GetInt64();
		case cinema::DA_REAL:
			return maxon::Int64(data.GetFloat());
		default:
			return otherwise;
	}
}

// Whether a field is asked for: its own kind, or a kind computed from it (age / lifetime).
maxon::Bool IsWanted(const maxon::BaseArray<ELEMENT>& wanted, ELEMENT which)
{
	if (wanted.Contains(which))
		return true;
	return (which == ELEMENT::PARTICLE_AGE || which == ELEMENT::PARTICLE_LIFETIME) && wanted.Contains(ELEMENT::PARTICLE_AGE_NORMALIZED);
}

} // namespace

maxon::Result<XPREAD> ReadXParticles(const cinema::BaseObject* emitter, const maxon::BaseArray<ELEMENT>& wanted, ParticleTable& table,
	maxon::Float64* seconds)
{
	iferr_scope;
	table.Reset();
	const maxon::TimeValue started = maxon::TimeValue::GetTime();
	finally
	{
		if (seconds)
			*seconds = (maxon::TimeValue::GetTime() - started).GetSeconds();
	};
	if (!emitter)
		return XPREAD::NOT_EMITTER;

	// The fields: place, radius, colour, then what is wanted, each with its number of floats per particle.
	maxon::String fields = "PRC"_s;
	maxon::Int perParticle = 3 + 1 + 4;
	maxon::BaseArray<const Field*> optional;
	for (const Field& field : OPTIONAL_FIELDS)
	{
		if (!IsWanted(wanted, field.which))
			continue;
		optional.Append(&field) iferr_return;
		fields.AppendChar(field.letter) iferr_return;
		perParticle += ELEMENT_ATTRIBUTES[maxon::Int(field.which)].size;
	}

	// Python's lock for the whole read (GePython takes it again where it needs it; taking it twice on one thread is allowed).
	cinema::GePythonGIL lock;
	cinema::GePython python;
	if (!python.Init("cyclesrender_xparticles"_s) || !python.Run(maxon::String(READER_SCRIPT)))
		return XPREAD::NO_PYTHON;
	if (!python.SetNode("cr_emitter"_s, emitter) || !python.SetString("cr_fields"_s, fields))
		return XPREAD::NO_PYTHON;
	cinema::GeData answer;
	if (!python.CallFunction("cr_read"_s, &answer))
		return XPREAD::FAILED;
	const maxon::Int64 count = WholeNumber(answer, -3);
	if (count == -1)
		return XPREAD::NO_MODULE;
	if (count == -2)
		return XPREAD::NOT_EMITTER;
	if (count < 0)
		return XPREAD::FAILED;

	const maxon::Int total = maxon::Int(count) * perParticle;
	table.values.Resize(total) iferr_return;
	if (total > 0)
	{
		// The block straight into the table's memory: its address and size as text (exact, whatever their size).
		const maxon::UInt64 address = maxon::UInt64(reinterpret_cast<maxon::UInt>(table.values.GetFirst()));
		const maxon::UInt64 bytes = maxon::UInt64(total) * SIZEOF(maxon::Float32);
		if (!python.SetString("cr_address"_s, maxon::String::UIntToString(address)) || !python.SetString("cr_size"_s, maxon::String::UIntToString(bytes)))
		{
			table.Reset();
			return XPREAD::FAILED;
		}
		cinema::GeData copied;
		if (!python.CallFunction("cr_copy"_s, &copied) || WholeNumber(copied, 0) != 1)
		{
			table.Reset();
			return XPREAD::FAILED;
		}
	}

	// Where each column starts, in the order of the fields.
	const maxon::Int n = maxon::Int(count);
	table.count = n;
	table.positions = 0;
	table.columns[maxon::Int(ELEMENT::PARTICLE_RADIUS)] = 3 * n;
	table.columns[maxon::Int(ELEMENT::PARTICLE_COLOR)] = 4 * n;
	maxon::Int at = 8 * n;
	for (const Field* const field : optional)
	{
		table.columns[maxon::Int(field->which)] = at;
		at += ELEMENT_ATTRIBUTES[maxon::Int(field->which)].size * n;
	}
	return XPREAD::OK;
}

} // namespace cyclesrender
