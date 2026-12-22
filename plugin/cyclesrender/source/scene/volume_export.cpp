// SPDX-License-Identifier: Apache-2.0
// Volume grids as a `volume` item with its material (volume_export.h).

#include "c4d.h"
#include "ddoc.h"
#include "lib_volumeobject.h"
#include "maxon/hashmap.h"
#include "maxon/volume.h"
#include "maxon/volumetools.h"
#include "ovolumesequence.h"
#include "ovolumeset.h"

#include "tcyclesobject.h"

#include "../ids.h"
#include "../sdk_compat.h"
#include "../materials/node_graph.h"
#include "../platform/file_lock.h"
#include "../platform/shared_memory.h"
#include "../tags/object_tag.h"
#include "document_colors.h"
#include "parameters.h"
#include "volume_export.h"

namespace cyclesrender
{

// What was last written for a volume item: which grids, and into which file.
struct WrittenVolume
{
	maxon::UInt64 source = 0;
	cinema::Filename file;
};

// The folder this Cinema 4D writes into, one per process (g_session): a folder of its own below VolumeFolder(), so that two
// Cinema 4D that share a preferences folder never write or delete each other's files, and what a crash leaves can be told
// from what is in use (the lock file, as materials/baked_files.cpp has it).
struct VolumeSession
{
	cinema::Filename folder;                        ///< empty until the first file is written
	void* lock = nullptr;                           ///< the lock file in the folder, held open; nullptr: it could not be made
	maxon::Int nextNumber = 1;                      ///< the number in the next temporary file's name
	maxon::BaseArray<cinema::Filename> undeleted;   ///< replaced files whose deletion failed (Blender was reading them): tried again
};

static const maxon::Char* const SESSION_PREFIX = "session-";
static const maxon::Char* const LOCK_FILE = "session.lock";

static maxon::HashMap<maxon::String, WrittenVolume> g_written;
static VolumeSession* g_session = nullptr;   // made when first needed (a Filename must not be made before Cinema 4D runs)
static maxon::Spinlock g_writtenLock;        // guards the two; no volume is written or read while holding it

// The folder the session folders lie in.
static cinema::Filename VolumeFolder()
{
	return cinema::GeGetC4DPath(C4D_PATH_PREFS) + cinema::Filename("cyclesrender"_s) + cinema::Filename("volumes"_s);
}

cinema::Filename GetVolumeFilesFolder()
{
	return VolumeFolder();
}

// @p text as a zero-terminated string in @p out, for the platform's file functions (platform/file_lock.h).
static maxon::Result<void> ToCString(const maxon::String& text, maxon::BaseArray<maxon::Char>& out)
{
	iferr_scope;
	out = text.GetCString() iferr_return;
	out.Append('\0') iferr_return;
	return maxon::OK;
}

// This session's folder, made when it is first asked for; an empty name when it cannot be made. g_writtenLock is held.
static cinema::Filename GetSessionFolder()
{
	if (!g_session)
	{
		iferr (g_session = NewObj(VolumeSession))
		{
			g_session = nullptr;
			return cinema::Filename();
		}
	}
	if (g_session->folder.IsPopulated())
		return g_session->folder;
	const maxon::String name = maxon::String(SESSION_PREFIX) + FormatString("@-@", maxon::Int64(platform::CurrentProcessId()),
		maxon::String::HexToString(maxon::UInt64(platform::UnixTime() * 1000.0), false));
	const cinema::Filename folder = VolumeFolder() + cinema::Filename(name);
	// Twice: a process starting at the same moment may take the empty folder for one left behind.
	for (maxon::Int attempt = 0; attempt < 2 && !g_session->lock; ++attempt)
	{
		if (!cinema::GeFExist(folder, true) && !cinema::GeFCreateDirRec(folder))
			continue;
		maxon::BaseArray<maxon::Char> path;
		iferr (ToCString((folder + cinema::Filename(maxon::String(LOCK_FILE))).GetString(), path))
			break;
		g_session->lock = platform::HoldFileLock(path.GetFirst(), true);
	}
	// (Without the lock the folder is used all the same: no other process takes files from a folder without a lock file.)
	if (!cinema::GeFExist(folder, true))
		return cinema::Filename();
	g_session->folder = folder;
	return folder;
}

// Deletes the replaced files whose deletion failed before. g_writtenLock is held.
static void DeleteReplacedFiles(VolumeSession& session)
{
	for (maxon::Int i = session.undeleted.GetCount() - 1; i >= 0; --i)
	{
		cinema::GeFKill(session.undeleted[i]);
		if (!cinema::GeFExist(session.undeleted[i]))
		{
			session.undeleted.Erase(i) iferr_ignore("Erasing an element that exists does not fail.");
		}
	}
}

void FreeVolumeFiles()
{
	maxon::ScopedLock lock(g_writtenLock);
	for (const auto& entry : g_written)
		cinema::GeFKill(entry.GetValue().file);
	g_written.Reset();
	if (!g_session)
		return;
	DeleteReplacedFiles(*g_session);
	if (g_session->lock)
	{
		platform::ReleaseFileLock(g_session->lock);
		// The lock goes only with the last file: one that could not be deleted is then left to the next start's clean-up.
		if (g_session->undeleted.IsEmpty())
			cinema::GeFKill(g_session->folder + cinema::Filename(maxon::String(LOCK_FILE)));
	}
	// (Without GE_FKILL_RECURSIVE an empty folder only.)
	if (g_session->folder.IsPopulated())
		cinema::GeFKill(g_session->folder, GE_FKILL_DIRECTORY);
	DeleteObj(g_session);
}

// --- what earlier sessions left --------------------------------------------------------------------------

static maxon::Bool IsHexDigit(maxon::Utf32Char c)
{
	return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'F') || (c >= 'a' && c <= 'f');
}

// A name this module gives to a file: the id of a volume item ("volume_", "fog_" or "octanevolume_" and hex digits), then
// hex digits, "_" and "-", then ".vdb" or ".writing.vdb". Nothing else is ever taken for one of ours.
static maxon::Bool IsVolumeFileName(const maxon::String& name)
{
	maxon::Int position = 0;
	if (name.StartsWith("volume_"_s))
		position = 7;
	else if (name.StartsWith("fog_"_s))
		position = 4;
	else if (name.StartsWith("octanevolume_"_s))
		position = 13;
	else
		return false;
	const maxon::Int end = name.GetLength() - (name.EndsWith(".writing.vdb"_s) ? 12 : 4);
	if (!name.EndsWith(".vdb"_s) || end <= position)
		return false;
	for (maxon::Int i = position; i < end; ++i)
	{
		if (!IsHexDigit(name[i]) && name[i] != '_' && name[i] != '-')
			return false;
	}
	return true;
}

// "session-<process id>-<hex time>".
static maxon::Bool IsSessionFolderName(const maxon::String& name)
{
	const maxon::Int start = 8;   // the length of SESSION_PREFIX
	if (!name.StartsWith(maxon::String(SESSION_PREFIX)))
		return false;
	maxon::Int digits = 0;
	while (start + digits < name.GetLength() && name[start + digits] >= '0' && name[start + digits] <= '9')
		++digits;
	const maxon::Int time = start + digits + 1;
	if (digits < 1 || time >= name.GetLength() || name[time - 1] != '-')
		return false;
	for (maxon::Int i = time; i < name.GetLength(); ++i)
	{
		if (!IsHexDigit(name[i]))
			return false;
	}
	return true;
}

// The names of the entries of @p folder: files, or folders.
static maxon::Result<maxon::BaseArray<maxon::String>> ListFolder(const cinema::Filename& folder, maxon::Bool folders)
{
	iferr_scope;
	maxon::BaseArray<maxon::String> names;
	cinema::AutoAlloc<cinema::BrowseFiles> browse;
	if (!browse)
		return maxon::OutOfMemoryError(MAXON_SOURCE_LOCATION);
	browse->Init(folder, 0);
	while (browse->GetNext())
	{
		if (browse->IsDir() == folders)
		{
			names.Append(browse->GetFilename().GetString()) iferr_return;
		}
	}
	return names;
}

// Empties one session folder of another process if that process is not running any more: then its lock file can be opened.
// Files are deleted only by the names this module gives; the folder goes only when that left it empty.
static maxon::Result<void> RemoveSessionFolder(const cinema::Filename& folder)
{
	iferr_scope;
	const cinema::Filename lockFile = folder + cinema::Filename(maxon::String(LOCK_FILE));
	if (cinema::GeFExist(lockFile))
	{
		maxon::BaseArray<maxon::Char> path;
		ToCString(lockFile.GetString(), path) iferr_return;
		void* const lock = platform::HoldFileLock(path.GetFirst(), false);
		if (!lock)
			return maxon::OK;   // that session is still running
		finally
		{
			platform::ReleaseFileLock(lock);
		};
		const maxon::BaseArray<maxon::String> files = ListFolder(folder, false) iferr_return;
		maxon::Bool left = false;
		for (const maxon::String& name : files)
		{
			if (name == maxon::String(LOCK_FILE))
				continue;
			const cinema::Filename file = folder + cinema::Filename(name);
			if (IsVolumeFileName(name))
				cinema::GeFKill(file);
			left = left || cinema::GeFExist(file);
		}
		if (left)
			return maxon::OK;   // not ours, or open in a program: the folder and its lock stay for the next start
	}
	// Without its lock file (now, or because its session is just being set up or ended half-way) the folder goes only when it
	// is empty: GE_FKILL_DIRECTORY without GE_FKILL_RECURSIVE.
	cinema::GeFKill(lockFile);
	const maxon::BaseArray<maxon::String> files = ListFolder(folder, false) iferr_return;
	const maxon::BaseArray<maxon::String> folders = ListFolder(folder, true) iferr_return;
	if (files.IsEmpty() && folders.IsEmpty())
		cinema::GeFKill(folder, GE_FKILL_DIRECTORY);
	return maxon::OK;
}

// RemoveVolumeFilesOfEarlierSessions(), with the error for its caller to print.
static maxon::Result<void> RemoveEarlierSessions()
{
	iferr_scope;
	const cinema::Filename root = VolumeFolder();
	if (!cinema::GeFExist(root, true))
		return maxon::OK;
	maxon::String own;
	{
		maxon::ScopedLock lock(g_writtenLock);
		if (g_session && g_session->folder.IsPopulated())
			own = g_session->folder.GetFileString();
	}
	const maxon::BaseArray<maxon::String> folders = ListFolder(root, true) iferr_return;
	for (const maxon::String& name : folders)
	{
		if (IsSessionFolderName(name) && name != own)
		{
			RemoveSessionFolder(root + cinema::Filename(name)) iferr_return;
		}
	}
	// Before there were session folders the files lay in the folder itself, and stayed there after a crash. (One that is open
	// in a program cannot be deleted and stays.)
	const maxon::BaseArray<maxon::String> files = ListFolder(root, false) iferr_return;
	for (const maxon::String& name : files)
	{
		if (IsVolumeFileName(name))
			cinema::GeFKill(root + cinema::Filename(name));
	}
	return maxon::OK;
}

void RemoveVolumeFilesOfEarlierSessions()
{
	iferr (RemoveEarlierSessions())
	{
		ApplicationOutput("Cycles Render: volume files of earlier sessions could not be removed: @", err);
	}
}

// --- the grids' file -------------------------------------------------------------------------------------

// The .vdb file a Volume Loader read these grids from, or an empty name.
static cinema::Filename FindLoadedFile(const VolumeSource& source, const cinema::BaseDocument* doc)
{
	if (!source.set)
		return cinema::Filename();
	cinema::Filename file = GetFilenameParameter(source.set, ID_VOLUMESET_PATH);
	if (!file.IsPopulated())
	{
		const maxon::String text = GetStringParameter(source.set, ID_VOLUMESET_PATH);
		if (text.IsPopulated())
			file = cinema::Filename(text);
	}
	if (file.IsPopulated())
	{
		if (cinema::GeFExist(file))
			return file;
		// A name relative to the document's folder.
		const cinema::Filename beside = doc ? doc->GetDocumentPath() + file : cinema::Filename();
		if (beside.IsPopulated() && cinema::GeFExist(beside))
			return beside;
	}

	// A loader names the frame's Volume Set after its file.
	if (source.owner && source.owner->GetType() == Ovolumeloader)
	{
		cinema::Filename first = GetFilenameParameter(source.owner, ID_VOLUMESEQUENCE_PATH);
		if (!first.IsPopulated())
			first = cinema::Filename(GetStringParameter(source.owner, ID_VOLUMESEQUENCE_PATH));
		if (first.IsPopulated())
		{
			const maxon::String name = FormatString("@.vdb", source.set->GetName());
			file = first.GetDirectory() + cinema::Filename(name);
			if (cinema::GeFExist(file))
				return file;
			const cinema::Filename beside = doc ? doc->GetDocumentPath() + file : cinema::Filename();
			if (beside.IsPopulated() && cinema::GeFExist(beside))
				return beside;
		}
	}
	return cinema::Filename();
}

// How many document units one unit of a loaded file is.
static maxon::Float64 LoadedUnitScale(const VolumeSource& source, const cinema::BaseDocument* doc)
{
	const cinema::BaseList2D* holder = nullptr;
	maxon::Int32 parameter = 0;
	if (source.owner && source.owner->GetType() == Ovolumeloader)
	{
		holder = source.owner;
		parameter = ID_VOLUMESEQUENCE_UNIT_SCALE;
	}
	else if (source.set)
	{
		holder = source.set;
		parameter = ID_VOLUMESET_UNIT_SCALE;
	}
	if (!holder || !doc)
		return 1.0;

	const cinema::GeData fileData = GetParameterData(holder, parameter);
	cinema::GeData documentData;
	doc->GetParameter(ConstDescIDLevel(cinema::DOCUMENT_DOCUNIT), documentData, cinema::DESCFLAGS_GET::NONE);
	const cinema::UnitScaleData* const fileUnit = fileData.GetCustomDataType<cinema::UnitScaleData>();
	const cinema::UnitScaleData* const documentUnit = documentData.GetCustomDataType<cinema::UnitScaleData>();
	if (!fileUnit || !documentUnit)
		return 1.0;
	const maxon::Float64 scale = cinema::CalculateTranslationScale(fileUnit, documentUnit);
	return scale > 0.0 ? scale : 1.0;
}

static maxon::Result<maxon::UInt64> HashFile(const cinema::Filename& file)
{
	iferr_scope;

	cinema::AutoAlloc<cinema::BaseFile> handle;
	if (!handle || !handle->Open(file, cinema::FILEOPEN::READ, cinema::FILEDIALOG::NONE, cinema::BYTEORDER::V_INTEL))
		return maxon::IoError(MAXON_SOURCE_LOCATION, maxon::Url(), "The volume file could not be read back."_s);
	maxon::BaseArray<maxon::Char> buffer;
	buffer.Resize(1 << 20) iferr_return;
	maxon::UInt64 hash = 0x766F6C756D65ull;
	maxon::Int64 remaining = handle->GetLength();
	while (remaining > 0)
	{
		const maxon::Int count = maxon::Int(maxon::Min(remaining, maxon::Int64(buffer.GetCount())));
		if (handle->ReadBytes(buffer.GetFirst(), count, true) != count)
			return maxon::IoError(MAXON_SOURCE_LOCATION, maxon::Url(), "The volume file could not be read back."_s);
		hash = HashBytes(buffer.GetFirst(), count, hash);
		remaining -= count;
	}
	handle->Close();
	return hash;
}

cinema::Filename FindVolumeFile(const maxon::String& id, maxon::UInt64 sourceKey)
{
	cinema::Filename file;
	{
		maxon::ScopedLock lock(g_writtenLock);
		const auto* const known = g_written.Find(id);
		if (known && known->GetValue().source == sourceKey)
			file = known->GetValue().file;
	}
	return file.IsPopulated() && cinema::GeFExist(file) ? file : cinema::Filename();
}

maxon::Result<cinema::Filename> SaveVolumeFile(const maxon::String& id, maxon::BaseArray<maxon::Volume>& volumes, maxon::UInt64 sourceKey)
{
	iferr_scope;

	cinema::Filename folder;
	maxon::Int number = 0;
	{
		maxon::ScopedLock lock(g_writtenLock);
		folder = GetSessionFolder();
		if (g_session)
			number = g_session->nextNumber++;
	}
	if (!folder.IsPopulated())
		return maxon::IoError(MAXON_SOURCE_LOCATION, maxon::Url(), "The folder for volume files could not be created."_s);

	// (Numbered: the IPR and a final frame may save the same volume at the same time.)
	const cinema::Filename temporary = folder + cinema::Filename(id + "-"_s + maxon::String::IntToString(number) + ".writing.vdb"_s);
	finally
	{
		if (cinema::GeFExist(temporary))
			cinema::GeFKill(temporary);
	};
	const maxon::Url url = cinema::MaxonConvert(temporary, cinema::MAXONCONVERTMODE::WRITE);
	maxon::VolumeToolsInterface::SaveVDBFile(url, 1.0, volumes) iferr_return;

	const maxon::UInt64 hash = HashFile(temporary) iferr_return;
	const cinema::Filename file = folder + cinema::Filename(id + "_"_s + maxon::String::HexToString(hash, false) + ".vdb"_s);
	// (It is there already when the same content was saved before; also when another export has just renamed its own to it.)
	if (!cinema::GeFExist(file) && !cinema::GeFMove(temporary, file) && !cinema::GeFExist(file))
		return maxon::IoError(MAXON_SOURCE_LOCATION, maxon::Url(), "The volume file could not be renamed."_s);

	maxon::ScopedLock lock(g_writtenLock);
	if (g_session)
	{
		const auto* const known = g_written.Find(id);
		if (known && known->GetValue().file != file)
		{
			// The deletion may fail while Blender reads the file: then it is tried again at the next one and at the end.
			g_session->undeleted.Append(known->GetValue().file) iferr_ignore("The file is then left to the next start's clean-up.");
		}
		// (The file just saved is in use again if it had been replaced before.)
		for (maxon::Int i = g_session->undeleted.GetCount() - 1; i >= 0; --i)
		{
			if (g_session->undeleted[i] == file)
			{
				g_session->undeleted.Erase(i) iferr_ignore("Erasing an element that exists does not fail.");
			}
		}
		DeleteReplacedFiles(*g_session);
	}
	WrittenVolume written;
	written.source = sourceKey;
	written.file = file;
	g_written.Insert(id, written) iferr_return;
	return file;
}

// Saves the grids to a .vdb file named after its content and returns the file.
static maxon::Result<cinema::Filename> SaveGrids(const maxon::String& id, const maxon::BaseArray<const cinema::VolumeObject*>& grids,
	const maxon::BaseArray<maxon::String>& names, maxon::UInt64 sourceKey)
{
	iferr_scope;

	const cinema::Filename known = FindVolumeFile(id, sourceKey);
	if (known.IsPopulated())
		return known;

	maxon::BaseArray<maxon::Volume> volumes;
	for (maxon::Int index = 0; index < grids.GetCount(); ++index)
	{
		maxon::Volume volume(grids[index]->GetVolume());
		// A grid written under another name than its own (one without a name, ExportVolume): renamed
		// on a copy of its own, so that the grid of Cinema 4D's cache keeps its name.
		if (volume.GetGridName() != names[index])
		{
			volume.MakeWritable() iferr_return;
			volume.SetGridName(names[index]);
		}
		volumes.Append(std::move(volume)) iferr_return;
	}
	return SaveVolumeFile(id, volumes, sourceKey);
}

// The volume's own material, `<id>.material`: a Principled Volume reading the grids by name, with the values of a Cycles
// Object tag on the owner. Returns its id.
static maxon::Result<maxon::String> WriteOwnMaterial(SceneWriter& writer, cinema::BaseDocument* doc, const maxon::String& id, const VolumeSource& source,
	const maxon::BaseArray<maxon::String>& names, const maxon::String& firstFog)
{
	iferr_scope;
	const cinema::BaseTag* const tag = FindObjectTag(source.owner, CYCLESOBJECT_VOLUME_ENABLE);
	auto has = [&names](const maxon::Char* name) -> maxon::Bool
	{
		return names.Contains(maxon::String(name));
	};
	maxon::String densityGrid = GetStringParameter(tag, CYCLESOBJECT_VOLUME_DENSITY_GRID);
	if (densityGrid.IsEmpty())
		densityGrid = has("density") ? "density"_s : firstFog;
	maxon::String temperatureGrid = GetStringParameter(tag, CYCLESOBJECT_VOLUME_TEMPERATURE_GRID);
	// "flames" is what EmberGen calls its fire grid; "heat" and "flame" are Blender's and Houdini's.
	for (const maxon::Char* name : { "temperature", "flames", "flame", "heat" })
	{
		if (temperatureGrid.IsEmpty() && has(name))
			temperatureGrid = maxon::String(name);
	}
	maxon::String colorGrid = GetStringParameter(tag, CYCLESOBJECT_VOLUME_COLOR_GRID);
	if (colorGrid.IsEmpty())
		colorGrid = has("color") ? "color"_s : (has("Cd") ? "Cd"_s : maxon::String());

	// The tag's colours are colour parameters like a material's (DocumentColors::Input).
	const DocumentColors colors(doc);
	NodeGraph graph;
	const maxon::Int shader = graph.Add("ShaderNodeVolumePrincipled") iferr_return;
	const maxon::Int output = graph.Add("ShaderNodeOutputMaterial") iferr_return;
	graph.SetInputJson(shader, "Density Attribute", JsonQuoted(densityGrid));
	graph.SetInputJson(shader, "Color Attribute", JsonQuoted(colorGrid));
	graph.SetInput(shader, "Density", GetFloatParameter(tag, CYCLESOBJECT_VOLUME_DENSITY, 1.0));
	graph.SetInput(shader, "Color", colors.Input(GetVectorParameter(tag, CYCLESOBJECT_VOLUME_COLOR, cinema::Vector(0.5))));
	graph.SetInput(shader, "Anisotropy", GetFloatParameter(tag, CYCLESOBJECT_VOLUME_ANISOTROPY, 0.0));
	const maxon::Float64 emission = GetFloatParameter(tag, CYCLESOBJECT_VOLUME_EMISSION_STRENGTH, 0.0);
	graph.SetInput(shader, "Emission Strength", emission);
	graph.SetInput(shader, "Emission Color", colors.Input(GetVectorParameter(tag, CYCLESOBJECT_VOLUME_EMISSION_COLOR, cinema::Vector(1.0))));

	// Fire. A real temperature (Blender's own smoke: the grid times "Temperature" is kelvin) glows
	// as a black body. The fire grids of other programs (EmberGen's "flames", 0 to about 4) say
	// how bright the fire is: there the grid drives the emission's strength, and its colour is
	// that of a black body at grid times "Temperature".
	const maxon::Float64 fire = GetFloatParameter(tag, CYCLESOBJECT_VOLUME_BLACKBODY, 1.0);
	const maxon::Float64 kelvin = GetFloatParameter(tag, CYCLESOBJECT_VOLUME_TEMPERATURE, 1000.0);
	maxon::Int32 fireMode = GetIntParameter(tag, CYCLESOBJECT_VOLUME_FIRE_MODE, CYCLESOBJECT_VOLUME_FIRE_MODE_AUTO);
	if (fireMode == CYCLESOBJECT_VOLUME_FIRE_MODE_AUTO)
		fireMode = temperatureGrid == "temperature"_s ? CYCLESOBJECT_VOLUME_FIRE_MODE_TEMPERATURE : CYCLESOBJECT_VOLUME_FIRE_MODE_BRIGHTNESS;
	const maxon::Bool brightness = temperatureGrid.IsPopulated() && fire > 0.0 && fireMode == CYCLESOBJECT_VOLUME_FIRE_MODE_BRIGHTNESS;
	graph.SetInputJson(shader, "Temperature Attribute", JsonQuoted(brightness ? maxon::String() : temperatureGrid));
	if (brightness)
	{
		const maxon::Int attribute = graph.Add("ShaderNodeAttribute") iferr_return;
		graph.SetProperty(attribute, "attribute_name", temperatureGrid);
		const maxon::Int toKelvin = graph.Add("ShaderNodeMath") iferr_return;
		graph.SetProperty(toKelvin, "operation", "MULTIPLY"_s);
		graph.SetInput(toKelvin, "Value_001", kelvin);
		graph.Link(NodeOutput { attribute, "Fac"_s }, toKelvin, "Value") iferr_return;
		const maxon::Int colour = graph.Add("ShaderNodeBlackbody") iferr_return;
		graph.Link(NodeOutput { toKelvin, "Value"_s }, colour, "Temperature") iferr_return;
		graph.Link(NodeOutput { colour, "Color"_s }, shader, "Emission Color") iferr_return;
		// strength = grid * intensity + the tag's own even glow
		const maxon::Int strength = graph.Add("ShaderNodeMath") iferr_return;
		graph.SetProperty(strength, "operation", "MULTIPLY_ADD"_s);
		graph.SetInput(strength, "Value_001", fire);
		graph.SetInput(strength, "Value_002", emission);
		graph.Link(NodeOutput { attribute, "Fac"_s }, strength, "Value") iferr_return;
		graph.Link(NodeOutput { strength, "Value"_s }, shader, "Emission Strength") iferr_return;
	}
	// A temperature grid glows as fire. Without one nothing may glow: the node would fall back to
	// one temperature for the whole grid.
	graph.SetInput(shader, "Temperature", kelvin);
	graph.SetInput(shader, "Blackbody Intensity", temperatureGrid.IsPopulated() && !brightness ? fire : 0.0);
	graph.Link(NodeOutput { shader, "Volume"_s }, output, "Volume") iferr_return;

	const maxon::String materialId = id + ".material"_s;
	JsonWriter& json = writer.BeginItem("material", materialId);
	graph.Write(json);
	writer.EndItem();
	return materialId;
}

maxon::Result<maxon::Bool> ExportVolume(SceneWriter& writer, const Coords& coords, cinema::BaseDocument* doc, const maxon::String& id,
	const VolumeSource& source, const maxon::String& materialId)
{
	iferr_scope;

	// The grids that can render, and their names.
	maxon::BaseArray<const cinema::VolumeObject*> grids;
	maxon::BaseArray<maxon::String> names;
	maxon::String firstFog;
	maxon::Bool renamed = false;
	maxon::Bool distanceField = false;
	maxon::UInt64 sourceKey = maxon::UInt64(reinterpret_cast<maxon::UInt>(doc));
	for (const cinema::VolumeObject* grid : source.grids)
	{
		const maxon::VolumeInterface* const volume = grid ? grid->GetVolume() : nullptr;
		if (!volume)
			continue;
		const maxon::GRIDCLASS gridClass = volume->GetGridClass();
		if (gridClass == maxon::GRIDCLASS::SDF)
		{
			distanceField = true;
			continue;
		}
		maxon::String name = volume->GetGridName();
		// The grid of a Volume Builder has no name in Cinema 4D 2024.5 (2027: the object's name,
		// measured), and Blender reads grids by name: one without gets one here.
		renamed = renamed || name.IsEmpty();
		if (name.IsEmpty())
			name = names.IsEmpty() && gridClass == maxon::GRIDCLASS::FOG ? "density"_s : FormatString("grid_@", names.GetCount());
		if (gridClass == maxon::GRIDCLASS::FOG && firstFog.IsEmpty())
			firstFog = name;
		grids.Append(grid) iferr_return;
		names.Append(name) iferr_return;
		sourceKey = HashBytes(reinterpret_cast<const maxon::Char*>(&volume), SIZEOF(volume), sourceKey);
	}
	const maxon::Bool named = source.file.IsPopulated();
	if (grids.IsEmpty() && !named)
	{
		if (distanceField)
		{
			writer.Warn(FormatString("Volume \"@\": it holds only signed distance fields, which are surfaces for a Volume Mesher and no fog; it renders nothing.",
				source.owner ? source.owner->GetName() : maxon::String()));
		}
		return false;
	}
	// Files of other programs (EmberGen) leave the class of their grids unset: any grid that is
	// no distance field can be fog. Of a file named directly the names are not known here.
	if (firstFog.IsEmpty())
		firstFog = names.IsEmpty() ? "density"_s : names[0];

	// The file.
	maxon::Float64 unitScale = 1.0;
	// A file with a grid that had to be named (above) is written anew, with the names Blender is told.
	cinema::Filename file = named ? source.file : renamed ? cinema::Filename() : FindLoadedFile(source, doc);
	const maxon::Bool loaded = file.IsPopulated();
	if (loaded)
	{
		// A file named directly is in document units (Redshift's Volume object reads it so, measured), or in the units its object says
		// (Octane's volume object).
		unitScale = named ? source.fileScale : LoadedUnitScale(source, doc);
	}
	else
	{
		if (source.owner)
			sourceKey = sourceKey * 31 + maxon::UInt64(source.owner->GetDirty(cinema::DIRTYFLAGS::CACHE | cinema::DIRTYFLAGS::DATA));
		iferr (file = SaveGrids(id, grids, names, sourceKey))
		{
			writer.Warn(FormatString("Volume \"@\" could not be written for Blender and is left out. @", source.owner ? source.owner->GetName() : maxon::String(), err));
			return false;
		}
	}

	// The material: the one given (a Redshift volume material, a material of Cycles nodes), else a Principled Volume reading the
	// grids by name.
	maxon::String material = materialId;
	if (material.IsEmpty())
	{
		material = WriteOwnMaterial(writer, doc, id, source, names, firstFog) iferr_return;
	}

	maxon::Float64 matrix[16];
	// A grid in Cinema 4D's memory holds its place in the world, and so does the file saved from
	// it. A loaded file holds what its author gave it and is placed by the loader.
	coords.RawMatrix(loaded ? source.mg : cinema::Matrix(), unitScale, matrix);
	JsonWriter& json = writer.BeginItem("volume", id);
	json.String("path", file.GetString());
	json.Floats("matrix", matrix, 16);
	json.BeginArray("materials");
	json.String(nullptr, material);
	json.EndArray();
	writer.EndItem();
	if (source.owner)
		writer.NameItem(source.owner->GetName());   // for a Blender file saved from the scene (save_blend)
	return true;
}

} // namespace cyclesrender
